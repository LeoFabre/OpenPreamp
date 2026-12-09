// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#pragma once
// desktop/src/BridgeSupervisor.h — story 7.4's supervisor, ported off the 7.1 framework (story 7-10, AC 5).
//
// Spawns and SUPERVISES the SAME `nexus-bridge` Rust binary as a child process: the host process
// owns the engine + its ControlServer (127.0.0.1:51099) and the meter-shm writer; the bridge is a
// downstream CHILD that is the control client + meter reader and serves the SPA. Because the bridge
// is downstream of the audio process, killing/restarting it never touches the audio thread.
//
// Host code only — non-RT, never on the audio thread. No bridge surface is reimplemented in C++:
// this class only spawns/supervises/locates.
//
// Lifecycle decisions (settled with Leo 2026-07-26, unchanged by the port):
//  * the HOST picks the port and passes BRIDGE_LISTEN=<bindHost>:<port>; default 8088 (NOT 8080 =
//    the vite dev server), free-ephemeral fallback if taken. The bound port drives the URL list.
//  * ALWAYS spawn our own child; never attach to a pre-existing bridge.
//  * orphan cleanup: Windows Job Object with KILL_ON_JOB_CLOSE; POSIX own process group +
//    (Linux) PR_SET_PDEATHSIG; macOS has no PDEATHSIG, so story 7-10 D3 adds a PIDFILE: written at
//    spawn, removed on clean stop, and a stale one found at the next start() names a bridge we
//    spawned and lost — it is killed before a new one is started.

#include "Net.h"

#include <atomic>
#include <filesystem>
#include <functional>
#include <string>
#include <thread>
#include <vector>

class BridgeSupervisor
{
public:
    struct Config
    {
        std::filesystem::path bridgeBinary;                 // resolved nexus-bridge(.exe)
        std::filesystem::path staticDir;                    // bundled SPA → STATIC_DIR (may be empty in dev)
        std::filesystem::path sampleTowerDir;               // → SAMPLETOWER_DIR
        std::string ctrlAddr   = "127.0.0.1:51099";         // → NATIVE_CTRL_ADDR (engine control socket)
        std::string metersName;                             // → NEXUS_METERS_NAME (empty = bridge default)
        int         preferredPort = 8088;                   // tried first; free-ephemeral fallback if taken
        bool        systemLoopbackSupported = false;        // → NEXUS_SYSTEM_LOOPBACK (feeds /api/capabilities)

        // Story 7.5 — the host part of BRIDGE_LISTEN. Loopback by DEFAULT, so a fresh install is
        // unreachable from the network until the user deliberately changes it in the launcher.
        // "0.0.0.0" opens it. The bridge's own default stays 0.0.0.0 for the Bela: the per-host
        // difference is this default VALUE, not a second code path.
        std::string bindHost = "127.0.0.1";

        // Story 7.5 — directory holding auth.json (and midi-map.json: ONE config convention).
        // → NEXUS_CONFIG_DIR. Empty = leave unset and let the bridge use its own default
        // (/data/nexus/config), which is what the Bela wants (story 7-10 D4: <root>/config here).
        std::filesystem::path configDir;

        // Story 7-10 D3 — where the child's pid is recorded (empty = no pidfile, no stale cleanup).
        std::filesystem::path pidFile;
    };

    BridgeSupervisor() = default;
    ~BridgeSupervisor();
    BridgeSupervisor (const BridgeSupervisor&) = delete;
    BridgeSupervisor& operator= (const BridgeSupervisor&) = delete;

    // Kill a stale child from a previous run (pidfile), pick a port, spawn the child, and start the
    // supervision thread (health + liveness poll, restart on unexpected exit). A failed first
    // spawn is retried by the loop like any other (story 7-10 Task 3). Safe to call once; a second
    // call is ignored while running.
    void start (Config cfg);

    // Stop supervising and kill the child (also called by the destructor). Idempotent.
    void stop();

    // Notified (on the SUPERVISOR thread) when a respawn lands on a DIFFERENT port than before, so the
    // launcher can refresh its URL list. The callback must marshal to the UI thread itself. Set
    // before start(); the initial spawn does not fire it.
    void setOnPortChanged (std::function<void (int)> cb) { onPortChanged_ = std::move (cb); }

    bool isChildRunning() const noexcept { return childAlive_.load (std::memory_order_relaxed); }
    bool isHealthy()      const noexcept { return healthy_.load    (std::memory_order_relaxed); }
    int  port()           const noexcept { return port_.load       (std::memory_order_relaxed); }
    // The restart budget ran out: no child, port() is 0, nothing more will be tried until stop() +
    // start(). The launcher shows it instead of "starting…" forever (review 2026-10-28).
    bool gaveUp()         const noexcept { return gaveUp_.load     (std::memory_order_relaxed); }
    std::string baseUrl() const;   // http://127.0.0.1:<port> ("" until a port is chosen)

    // Reachable URLs for the launcher: localhost + one per connected, non-loopback IPv4
    // interface, all on the chosen port. DISPLAY ONLY — whether they answer depends on bindHost.
    std::vector<std::string> reachableUrls() const;

    // --- helpers exposed for host tests -------------------------------------------------------
    // First free TCP port on `probeHost` at/above `preferred` (scans a small range, then asks the
    // OS for an ephemeral port). Returns 0 only if even an ephemeral bind fails. `probeHost` must
    // match the host the CHILD will actually bind; empty falls back to loopback (fail closed).
    static int pickFreePort (int preferred, const std::string& probeHost = "127.0.0.1");
    // Raw GET /api/health; true iff HTTP 200 + "bridge":true.
    static bool probeHealth (int port, int timeoutMs = 1000);
    // True iff `a` is an address a browser could actually reach the bridge on. Rejects IPv6,
    // loopback, link-local, multicast, broadcast and the unspecified address. Pure.
    static bool isListableAddress (const nxdesk::net::Addr& a);

private:
    void superviseLoop();
    bool spawnChild();
    void killChild();
    bool childProcessAlive();
    void killStaleFromPidFile();   // D3
    void writePidFile();
    void removePidFile();

    Config cfg_;
    std::atomic<int>  port_        { 0 };
    std::atomic<bool> childAlive_  { false };
    std::atomic<bool> healthy_     { false };
    std::atomic<bool> stopFlag_    { false };
    std::atomic<bool> gaveUp_      { false };
    std::atomic<int>  restarts_    { 0 };
    long long         spawnedAtMs_ = 0;      // supervisor thread only: start of the startup grace
    std::thread       superThread_;
    std::function<void (int)> onPortChanged_;

   #ifdef _WIN32
    void*         jobHandle_  = nullptr;   // HANDLE (Job Object, KILL_ON_JOB_CLOSE)
    void*         procHandle_ = nullptr;   // HANDLE (child process)
    unsigned long procId_     = 0;         // DWORD
   #else
    int           childPid_   = -1;
   #endif
};
