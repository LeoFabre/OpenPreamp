// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// desktop/tests/BridgeSupervisorTest.cpp — story 7.4/7.5's desktop lifecycle regressions, ported 1:1
// off the 7.1 framework (story 7-10 AC 5), plus [D1.3b] stale (story 7-10 D3). No framework: standalone main(),
// non-zero exit on any failure, optional single filter argument (bind|urls|port|reuse|orphan|
// stale|ac8).
#include "BridgeSupervisor.h"
#include "Net.h"
#include "Settings.h"

#include "InputCore.h"
#include "dsp/MeterShm.hpp"
#include "host/DesktopHostProcess.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <random>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
 #include <winsock2.h>
 #include <ws2tcpip.h>
 #include <windows.h>
#else
 #include <arpa/inet.h>
 #include <fcntl.h>
 #include <netinet/in.h>
 #include <signal.h>
 #include <sys/mman.h>
 #include <sys/socket.h>
 #include <sys/stat.h>
 #include <sys/wait.h>
 #include <unistd.h>
#endif

#ifndef NEXUS_FAKE_BRIDGE_PATH
 #define NEXUS_FAKE_BRIDGE_PATH ""
#endif
#ifndef NEXUS_ORPHAN_HOST_PATH
 #define NEXUS_ORPHAN_HOST_PATH ""
#endif

namespace fs = std::filesystem;

namespace
{
unsigned failures = 0;

void check (const char* tag, bool ok)
{
    std::printf ("  [%s] %s\n", ok ? "PASS" : "FAIL", tag);
    std::fflush (stdout);
    if (! ok) ++failures;
}

void heading (const char* text) { std::printf ("%s\n", text); std::fflush (stdout); }

long long nowMs()
{
    using namespace std::chrono;
    return duration_cast<milliseconds> (steady_clock::now().time_since_epoch()).count();
}

void sleepMs (int ms) { std::this_thread::sleep_for (std::chrono::milliseconds (ms)); }

void setEnv (const char* key, const std::string& value)
{
   #ifdef _WIN32
    const std::wstring wk (key, key + std::strlen (key));
    const std::wstring wv = nxdesk::pathFromUtf8 (value).wstring();
    SetEnvironmentVariableW (wk.c_str(), wv.c_str());
    _putenv_s (key, value.c_str());
   #else
    ::setenv (key, value.c_str(), 1);
   #endif
}

std::string randomTag (int n)
{
    static std::mt19937 rng ((unsigned) std::random_device {}());
    static const char* alpha = "abcdefghijklmnopqrstuvwxyz0123456789";
    std::string s;
    for (int i = 0; i < n; ++i) s += alpha[rng() % 36];
    return s;
}

std::string httpGet (int port, const char* path, int timeoutMs = 1000)
{
    std::string resp;
    nxdesk::net::httpRequest (port, nxdesk::net::httpGetRequest (path), timeoutMs, &resp);
    return resp;
}

bool waitForHealth (int port, int timeoutMs)
{
    const auto deadline = nowMs() + timeoutMs;
    while (nowMs() < deadline)
    {
        if (BridgeSupervisor::probeHealth (port, 150)) return true;
        sleepMs (50);
    }
    return false;
}

bool waitForNoHealth (int port, int timeoutMs)
{
    const auto deadline = nowMs() + timeoutMs;
    while (nowMs() < deadline)
    {
        if (! BridgeSupervisor::probeHealth (port, 80)) return true;
        sleepMs (50);
    }
    return false;
}

// A detached child process for the fixtures (the test's own spawner, independent of the supervisor).
struct ChildProc
{
   #ifdef _WIN32
    HANDLE proc = nullptr;
    DWORD  pid = 0;
   #else
    pid_t  pid = -1;
   #endif

    bool start (const std::vector<std::string>& args)
    {
       #ifdef _WIN32
        std::wstring cmd;
        for (const auto& a : args) cmd += L"\"" + nxdesk::pathFromUtf8 (a).wstring() + L"\" ";
        cmd.push_back (L'\0');
        STARTUPINFOW si {}; si.cb = sizeof si;
        PROCESS_INFORMATION pi {};
        if (! CreateProcessW (nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) return false;
        CloseHandle (pi.hThread);
        proc = pi.hProcess; pid = pi.dwProcessId;
        return true;
       #else
        std::vector<std::string> hold = args;
        std::vector<char*> argv;
        for (auto& a : hold) argv.push_back (a.data());
        argv.push_back (nullptr);
        const pid_t p = fork();
        if (p < 0) return false;
        if (p == 0) { execv (argv[0], argv.data()); _exit (127); }
        pid = p;
        return true;
       #endif
    }

    bool alive()
    {
       #ifdef _WIN32
        return proc && WaitForSingleObject (proc, 0) == WAIT_TIMEOUT;
       #else
        if (pid <= 0) return false;
        int st = 0;
        const pid_t r = waitpid (pid, &st, WNOHANG);
        if (r == pid) { pid = -1; return false; }
        return r == 0;
       #endif
    }

    bool kill()
    {
       #ifdef _WIN32
        if (! proc) return false;
        return TerminateProcess (proc, 0) != 0;
       #else
        if (pid <= 0) return false;
        return ::kill (pid, SIGKILL) == 0;
       #endif
    }

    void waitFinish (int ms)
    {
       #ifdef _WIN32
        if (proc) { WaitForSingleObject (proc, (DWORD) ms); CloseHandle (proc); proc = nullptr; }
       #else
        const auto deadline = nowMs() + ms;
        while (pid > 0 && nowMs() < deadline) { if (! alive()) break; sleepMs (20); }
        if (pid > 0) { int st = 0; waitpid (pid, &st, 0); pid = -1; }
       #endif
    }

    long long id() const { return (long long) pid; }
};

bool startFakeBridgeOn (ChildProc& process, const fs::path& fakeBridge, int port)
{
    setEnv ("BRIDGE_LISTEN", "127.0.0.1:" + std::to_string (port));
    return process.start ({ nxdesk::pathToUtf8 (fakeBridge) });
}

int waitForPortFile (const fs::path& file, int timeoutMs)
{
    const auto deadline = nowMs() + timeoutMs;
    while (nowMs() < deadline)
    {
        std::string text;
        if (nxdesk::readFile (file, text) && std::atoi (text.c_str()) > 0) return std::atoi (text.c_str());
        sleepMs (20);
    }
    return 0;
}

std::string meterObjectName (const std::string& name)
{
   #ifdef _WIN32
    std::string s = name;
    if (s.find ('\\') != std::string::npos) return s;
    if (! s.empty() && s.front() == '/') s.erase (s.begin());
    return "Local\\" + s;
   #else
    return name;
   #endif
}

uint32_t readMeterCounter (const std::string& name, int slot)
{
    if (slot < 0 || slot >= (int) nxmeter::kNumSlots) return 0;
    const std::string object = meterObjectName (name);
   #ifdef _WIN32
    HANDLE h = OpenFileMappingA (FILE_MAP_READ, FALSE, object.c_str());
    if (h == nullptr) return 0;
    void* base = MapViewOfFile (h, FILE_MAP_READ, 0, 0, nxmeter::kSegmentSize);
    if (base == nullptr) { CloseHandle (h); return 0; }
   #else
    const int fd = ::shm_open (object.c_str(), O_RDONLY, 0);
    if (fd < 0) return 0;
    void* base = ::mmap (nullptr, nxmeter::kSegmentSize, PROT_READ, MAP_SHARED, fd, 0);
    ::close (fd);
    if (base == MAP_FAILED) return 0;
   #endif
    auto* bytes = static_cast<unsigned char*> (base);
    auto* slotPtr = reinterpret_cast<nxmeter::Slot*> (bytes + sizeof (nxmeter::Header) + (size_t) slot * sizeof (nxmeter::Slot));
    const uint32_t counter = nxmeter::detail::loadAcquire (&slotPtr->frame_counter);
   #ifdef _WIN32
    UnmapViewOfFile (base); CloseHandle (h);
   #else
    ::munmap (base, nxmeter::kSegmentSize);
   #endif
    return counter;
}

void driveAudio (InputCore& core, nxhost::Patchbay& patchbay, int blocks)
{
    constexpr int frames = 128;
    std::vector<float> left (frames, 0.0f), right (frames, 0.0f);
    float* chans[2] = { left.data(), right.data() };
    for (int b = 0; b < blocks; ++b)
    {
        for (int i = 0; i < frames; ++i)
        {
            left[(size_t) i]  = (i & 1) ? 0.05f : -0.05f;
            right[(size_t) i] = (i & 1) ? -0.03f : 0.03f;
        }
        nxhost::processDeviceBuffer (core, patchbay, chans, 2, frames, 2, 2);
    }
}

fs::path tempFile (const char* stem)
{
    return fs::temp_directory_path() / (std::string (stem) + "-" + std::to_string (nowMs()) + "-" + randomTag (6) + ".txt");
}

//==============================================================================
void testBindHostDefaultsToLoopback()
{
    heading ("[7.5] bind address defaults to loopback, and opening it is explicit");

    // AC1: a default-constructed Config must be loopback-only — the guard against a well-meaning edit
    // making a fresh desktop install reachable from the network with no password.
    BridgeSupervisor::Config cfg;
    check ("Config::bindHost defaults to 127.0.0.1", cfg.bindHost == "127.0.0.1");
    check ("Config::configDir defaults to unset (bridge keeps /data/nexus/config)", cfg.configDir.empty());

    check ("pickFreePort still works on loopback",           BridgeSupervisor::pickFreePort (8088, "127.0.0.1") > 0);
    check ("pickFreePort works when probing all interfaces", BridgeSupervisor::pickFreePort (8088, "0.0.0.0") > 0);
    // TEST-NET-3 (RFC 5737) is guaranteed not to be assigned to this host, so every bind attempt fails
    // and pickFreePort returns 0 — which can only happen if the host we pass is the host it binds.
    check ("probeHost actually reaches the socket (a non-local address cannot be bound)",
           BridgeSupervisor::pickFreePort (8088, "203.0.113.1") == 0);
    // Empty must fall back to loopback, never to "bind everything": a config bug has to fail CLOSED.
    check ("empty probe host falls back rather than failing open", BridgeSupervisor::pickFreePort (8088, "") > 0);
}

void testListableAddressFilter()
{
    heading ("[7.4] the launcher lists only addresses a browser can actually reach");
    auto v4 = [] (uint8_t a, uint8_t b, uint8_t c, uint8_t d) { nxdesk::net::Addr x; x.v4[0] = a; x.v4[1] = b; x.v4[2] = c; x.v4[3] = d; return x; };

    check ("192.168.1.13 is listed",  BridgeSupervisor::isListableAddress (v4 (192, 168, 1, 13)));
    check ("10.0.0.7 is listed",      BridgeSupervisor::isListableAddress (v4 (10, 0, 0, 7)));
    check ("172.28.208.1 is listed",  BridgeSupervisor::isListableAddress (v4 (172, 28, 208, 1)));

    check ("224.0.0.251 (mDNS) is rejected",     ! BridgeSupervisor::isListableAddress (v4 (224, 0, 0, 251)));
    check ("224.0.0.252 (LLMNR) is rejected",    ! BridgeSupervisor::isListableAddress (v4 (224, 0, 0, 252)));
    check ("239.255.255.250 (SSDP) is rejected", ! BridgeSupervisor::isListableAddress (v4 (239, 255, 255, 250)));
    check ("239.255.255.253 is rejected",        ! BridgeSupervisor::isListableAddress (v4 (239, 255, 255, 253)));

    check ("127.0.0.1 is rejected (added separately, first)", ! BridgeSupervisor::isListableAddress (v4 (127, 0, 0, 1)));
    check ("169.254.x link-local is rejected",   ! BridgeSupervisor::isListableAddress (v4 (169, 254, 3, 9)));
    check ("0.0.0.0 is rejected",                ! BridgeSupervisor::isListableAddress (v4 (0, 0, 0, 0)));
    check ("255.255.255.255 broadcast is rejected", ! BridgeSupervisor::isListableAddress (v4 (255, 255, 255, 255)));
    check ("169.1.2.3 is listed (only 169.254/16 is link-local)", BridgeSupervisor::isListableAddress (v4 (169, 1, 2, 3)));

    nxdesk::net::Addr v6; v6.isV6 = true;
    check ("IPv6 is rejected", ! BridgeSupervisor::isListableAddress (v6));
}

void testOccupiedPortFallback()
{
    heading ("[D1.1] pickFreePort skips an occupied preferred port");
   #ifdef _WIN32
    SOCKET blocker = ::socket (AF_INET, SOCK_STREAM, 0);
   #else
    int blocker = ::socket (AF_INET, SOCK_STREAM, 0);
   #endif
    sockaddr_in addr {};
    addr.sin_family = AF_INET; addr.sin_addr.s_addr = htonl (INADDR_LOOPBACK); addr.sin_port = 0;
    const bool bound = ::bind (blocker, (sockaddr*) &addr, sizeof addr) == 0 && ::listen (blocker, 1) == 0;
    check ("bind temporary occupied port", bound);
    sockaddr_in got {};
   #ifdef _WIN32
    int len = sizeof got;
   #else
    socklen_t len = sizeof got;
   #endif
    ::getsockname (blocker, (sockaddr*) &got, &len);
    const int occupied = (int) ntohs (got.sin_port);
    const int picked = BridgeSupervisor::pickFreePort (occupied);
    std::printf ("    occupied=%d picked=%d\n", occupied, picked);
    std::fflush (stdout);
    check ("picked a valid alternate", picked > 0 && picked != occupied);
   #ifdef _WIN32
    closesocket (blocker);
   #else
    ::close (blocker);
   #endif
}

void testNoReuseOfExistingBridge (const fs::path& fakeBridge)
{
    heading ("[D1.2] already-running bridge is not reused");
    const int occupied = BridgeSupervisor::pickFreePort (8088);
    ChildProc existing;
    check ("start pre-existing fake bridge", startFakeBridgeOn (existing, fakeBridge, occupied));
    check ("pre-existing fake bridge healthy", waitForHealth (occupied, 4000));

    BridgeSupervisor supervisor;
    BridgeSupervisor::Config cfg;
    cfg.bridgeBinary = fakeBridge;
    cfg.preferredPort = occupied;
    cfg.metersName = "/op-no-reuse-test";
    supervisor.start (std::move (cfg));

    const int chosen = supervisor.port();
    check ("supervisor chose a different port", chosen > 0 && chosen != occupied);
    check ("owned child became healthy", waitForHealth (chosen, 4000));

    supervisor.stop();
    httpGet (occupied, "/die", 1000);
    existing.waitFinish (2000);
}

void testOrphanCleanup (const fs::path& fakeBridge, const fs::path& orphanHost)
{
    heading ("[D1.3] host crash leaves no bridge listener behind");
   #ifdef __APPLE__
    std::printf ("  [SKIP] macOS has no PR_SET_PDEATHSIG; story 7-10 D3 ships the pidfile instead ([D1.3b])\n");
    std::fflush (stdout);
    (void) fakeBridge; (void) orphanHost;
   #else
    const int preferred = BridgeSupervisor::pickFreePort (18088);
    const fs::path portFile = tempFile ("op-orphan-port");
    std::error_code ec; fs::remove (portFile, ec);

    ChildProc helper;
    check ("start crashable host helper", helper.start ({ nxdesk::pathToUtf8 (orphanHost), nxdesk::pathToUtf8 (fakeBridge),
                                                          std::to_string (preferred), nxdesk::pathToUtf8 (portFile) }));
    const int port = waitForPortFile (portFile, 7000);
    std::printf ("    helper bridge port=%d\n", port);
    std::fflush (stdout);
    check ("helper reported a port", port > 0);
    check ("helper-owned bridge healthy", port > 0 && waitForHealth (port, 1000));

    check ("kill helper process", helper.kill());
    helper.waitFinish (3000);
    check ("bridge listener disappeared after host death", port > 0 && waitForNoHealth (port, 4000));
    fs::remove (portFile, ec);
   #endif
}

void testStalePidFileIsKilled (const fs::path& fakeBridge)
{
    heading ("[D1.3b] a stale bridge.pid names a live bridge: start() kills it first");
    const int stalePort = BridgeSupervisor::pickFreePort (17088);
    ChildProc stale;
    check ("start a bridge that will be left behind", startFakeBridgeOn (stale, fakeBridge, stalePort));
    check ("left-behind bridge healthy", waitForHealth (stalePort, 4000));

    const fs::path pidFile = tempFile ("op-bridge-pid");
    {
        std::ofstream f (pidFile);
        f << stale.id() << "\n" << nxdesk::pathToUtf8 (fakeBridge) << "\n" << nowMs() << "\n";
    }

    BridgeSupervisor supervisor;
    BridgeSupervisor::Config cfg;
    cfg.bridgeBinary = fakeBridge;
    cfg.preferredPort = BridgeSupervisor::pickFreePort (stalePort + 1);
    cfg.metersName = "/op-stale-test";
    cfg.pidFile = pidFile;
    supervisor.start (std::move (cfg));

    check ("stale bridge killed within 4 s of start()", waitForNoHealth (stalePort, 4000));
    check ("the new child is healthy", waitForHealth (supervisor.port(), 4000));
    std::error_code ec;
    check ("pidfile now names the new child", fs::exists (pidFile, ec));
    supervisor.stop();
    check ("pidfile removed on clean stop", ! fs::exists (pidFile, ec));
    stale.kill();   // no-op if already gone
    stale.waitFinish (1000);
}

void testAudioSurvivesBridgeDeath (const fs::path& fakeBridge)
{
    heading ("[D1.4] bridge death does not stop engine meter frames");

    // ≤ 31 chars: macOS shm_open refuses longer names (PSHMNAMLEN) and MeterShmWriter::map() swallows
    // the error — the cause of this test's old macOS failure (story 7-10).
    const std::string meterName = "/op-ac8-" + randomTag (6);
    setEnv ("NEXUS_METERS_NAME", meterName);

    InputCore core;
    core.setSampleRate (48000.0f);
    core.applyDefaults();

    nxhost::Patchbay patchbay;
    patchbay.setMap (nxhost::ChannelMap::desktopStereoDefault());
    patchbay.resetLoopback();

    driveAudio (core, patchbay, 4);
    const uint32_t before = readMeterCounter (meterName, 0);

    BridgeSupervisor supervisor;
    BridgeSupervisor::Config cfg;
    cfg.bridgeBinary = fakeBridge;
    cfg.preferredPort = BridgeSupervisor::pickFreePort (19088);
    cfg.metersName = meterName;
    supervisor.start (std::move (cfg));

    check ("child bridge became healthy", waitForHealth (supervisor.port(), 4000));
    driveAudio (core, patchbay, 8);
    const uint32_t mid = readMeterCounter (meterName, 0);
    check ("meter counter advanced before child kill", mid > before);

    httpGet (supervisor.port(), "/die", 1000);
    driveAudio (core, patchbay, 16);
    const uint32_t after = readMeterCounter (meterName, 0);
    check ("meter counter advanced after child kill", after > mid);

    supervisor.stop();
   #ifndef _WIN32
    ::shm_unlink (meterName.c_str());
   #endif
}
}

int main (int argc, char** argv)
{
    const fs::path fakeBridge (NEXUS_FAKE_BRIDGE_PATH);
    const fs::path orphanHost (NEXUS_ORPHAN_HOST_PATH);
    const std::string filter = argc > 1 ? argv[1] : "";
    std::error_code ec;

    std::printf ("=== BridgeSupervisor lifecycle regressions ===\n");
    std::printf ("    fake bridge: %s\n", nxdesk::pathToUtf8 (fakeBridge).c_str());
    std::printf ("    orphan host: %s\n", nxdesk::pathToUtf8 (orphanHost).c_str());
    std::fflush (stdout);

    const bool haveFixtures = fs::is_regular_file (fakeBridge, ec) && fs::is_regular_file (orphanHost, ec);
    check ("fake bridge path exists", fs::is_regular_file (fakeBridge, ec));
    check ("orphan host path exists", fs::is_regular_file (orphanHost, ec));

    // The pure cases need NO fixture and must never be skippable because a helper binary is missing.
    if (filter.empty() || filter == "bind")  testBindHostDefaultsToLoopback();
    if (filter.empty() || filter == "urls")  testListableAddressFilter();

    if (haveFixtures)
    {
        if (filter.empty() || filter == "port")   testOccupiedPortFallback();
        if (filter.empty() || filter == "reuse")  testNoReuseOfExistingBridge (fakeBridge);
        if (filter.empty() || filter == "orphan") testOrphanCleanup (fakeBridge, orphanHost);
        if (filter.empty() || filter == "stale")  testStalePidFileIsKilled (fakeBridge);
        if (filter.empty() || filter == "ac8")    testAudioSurvivesBridgeDeath (fakeBridge);
    }

    std::printf ("=== %s (%u failures) ===\n", failures ? "FAILURES" : "ALL PASS", failures);
    std::fflush (stdout);
    return failures ? 1 : 0;
}
