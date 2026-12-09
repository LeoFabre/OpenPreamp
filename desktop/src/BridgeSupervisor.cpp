// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// desktop/src/BridgeSupervisor.cpp — see BridgeSupervisor.h.
#include "BridgeSupervisor.h"
#include "Log.h"
#include "Settings.h"   // pathToUtf8 / readFile / writeFileAtomic

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <fstream>
#include <sstream>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#ifdef _WIN32
 #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
 #endif
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
#else
 #include <cerrno>
 #include <signal.h>
 #include <sys/resource.h>
 #include <sys/wait.h>
 #include <unistd.h>
 #if defined(__linux__)
  #include <sys/prctl.h>
 #elif defined(__APPLE__)
  #include <libproc.h>
 #endif
 extern char** environ;
#endif

using nxdesk::log;
namespace fs = std::filesystem;

namespace
{
    constexpr int kPollMs           = 500;   // supervision cadence (liveness + health)
    constexpr int kRestartBackoffMs = 400;   // after an unexpected exit, before the respawn
    constexpr int kMaxRestarts      = 8;     // "in a row": reset to 0 once a child is seen healthy
    constexpr int kPortScanSpan     = 64;    // above the preferred port, before the ephemeral fallback
    constexpr int kMaxUnhealthy     = 3;     // failed health polls while alive before a respawn (~1.5 s)
    // A child that has not answered yet is BOOTING, not wedged, for this long after its spawn: the
    // first run of a freshly installed nexus-bridge.exe sits behind Defender's scan well past the
    // ~4 s the three polls allowed, and the 7.4 constants had it killed and respawned until the
    // budget ran out (review 2026-10-28). "Was healthy, then went silent" keeps the short fuse.
    constexpr long long kStartupGraceMs = 15000;

    void sleepMs (int ms) { std::this_thread::sleep_for (std::chrono::milliseconds (ms)); }

    long long nowMs()
    {
        using namespace std::chrono;
        return duration_cast<milliseconds> (system_clock::now().time_since_epoch()).count();
    }
}

//==============================================================================
int BridgeSupervisor::pickFreePort (int preferred, const std::string& probeHost)
{
    // Probe on the SAME host the child will bind (7.5): a port free on loopback may be occupied on
    // another interface, so a loopback-only probe followed by a 0.0.0.0 bind can fail at the child.
    const std::string host = probeHost.empty() ? std::string ("127.0.0.1") : probeHost;
    const int first = (preferred > 0 && preferred < 65536) ? preferred : 8088;
    const int last  = std::min (65535, first + kPortScanSpan);
    for (int p = first; p < last; ++p)
        if (nxdesk::net::probeListen (host, p) == p)
            return p;   // the probe socket is closed → free for the child; the race is benign
    // Nothing free in the scanned band (absurd on a desktop). Fall back to an ephemeral port.
    return nxdesk::net::probeListen (host, 0);   // 0 if even that fails — caller treats as failure
}

bool BridgeSupervisor::probeHealth (int port, int timeoutMs)
{
    if (port <= 0) return false;
    std::string resp;
    const int status = nxdesk::net::httpRequest (port, nxdesk::net::httpGetRequest ("/api/health"), timeoutMs, &resp);
    return status == 200 && resp.find ("\"bridge\":true") != std::string::npos;
}

bool BridgeSupervisor::isListableAddress (const nxdesk::net::Addr& a)
{
    if (a.isV6) return false;
    const auto o0 = a.v4[0];
    if (o0 == 0 && a.v4[1] == 0 && a.v4[2] == 0 && a.v4[3] == 0) return false;   // unspecified
    if (o0 == 0 || o0 == 127)                                       return false;   // 0.x / loopback (added separately)
    if (o0 == 169 && a.v4[1] == 254)                                return false;   // link-local: no DHCP happened
    // 224.0.0.0/4 is MULTICAST and 240.0.0.0/4 reserved — Windows lists the joined multicast groups
    // (224.0.0.251 mDNS, 239.255.255.250 SSDP) next to real addresses. Also covers 255.255.255.255.
    if (o0 >= 224) return false;
    return true;
}

//==============================================================================
BridgeSupervisor::~BridgeSupervisor() { stop(); }

std::string BridgeSupervisor::baseUrl() const
{
    const int p = port();
    return p > 0 ? ("http://127.0.0.1:" + std::to_string (p)) : std::string();
}

std::vector<std::string> BridgeSupervisor::reachableUrls() const
{
    std::vector<std::string> urls;
    const int p = port();
    if (p <= 0) return urls;
    urls.push_back ("http://127.0.0.1:" + std::to_string (p));   // always the loopback URL first
    for (const auto& a : nxdesk::net::localAddresses())
    {
        if (! isListableAddress (a)) continue;
        const std::string u = "http://" + nxdesk::net::toString (a) + ":" + std::to_string (p);
        bool dup = false;
        for (const auto& e : urls) if (e == u) { dup = true; break; }
        if (! dup) urls.push_back (u);
    }
    return urls;
}

//==============================================================================
void BridgeSupervisor::start (Config cfg)
{
    if (superThread_.joinable())
        return;   // already supervising

    cfg_ = std::move (cfg);
    stopFlag_.store (false);
    gaveUp_.store (false);
    restarts_.store (0);

    killStaleFromPidFile();   // D3: a bridge we spawned and lost (macOS has no PDEATHSIG)

    const int p = pickFreePort (cfg_.preferredPort, cfg_.bindHost);
    port_.store (p, std::memory_order_relaxed);
    if (p <= 0)
        log ("BridgeSupervisor: no free TCP port found — will keep retrying");
    else if (! spawnChild())
        log ("BridgeSupervisor: failed to spawn bridge child — will keep retrying");

    // Story 7-10 Task 3: the loop owns the retry. A failed pick/spawn above is seen by its first
    // iteration as "process gone" and gets the same backoff + budget as any later exit.
    superThread_ = std::thread ([this] { superviseLoop(); });
}

void BridgeSupervisor::stop()
{
    stopFlag_.store (true);
    if (superThread_.joinable())
        superThread_.join();
    killChild();
    removePidFile();
    childAlive_.store (false);
    healthy_.store (false);
}

void BridgeSupervisor::superviseLoop()
{
    int  unhealthy  = 0;       // consecutive failed health polls while the process is alive
    bool wasHealthy = false;   // this child answered at least once: the startup grace no longer applies

    while (! stopFlag_.load())
    {
        const bool alive = childProcessAlive();
        childAlive_.store (alive, std::memory_order_relaxed);

        bool needRespawn = false;

        if (! alive)
        {
            needRespawn = true;   // process gone (or never spawned)
        }
        else if (probeHealth (port(), 800))
        {
            healthy_.store (true, std::memory_order_relaxed);
            unhealthy = 0;
            restarts_.store (0);   // a healthy child clears the crash-loop budget ("in a row")
        }
        else if (nowMs() - spawnedAtMs_ < kStartupGraceMs && ! wasHealthy)
        {
            healthy_.store (false, std::memory_order_relaxed);   // still booting: not counted
        }
        else
        {
            healthy_.store (false, std::memory_order_relaxed);
            if (++unhealthy >= kMaxUnhealthy)
            {
                log ("BridgeSupervisor: bridge unresponsive for " + std::to_string (unhealthy) + " polls — restarting");
                needRespawn = true;
            }
        }
        if (healthy_.load (std::memory_order_relaxed)) wasHealthy = true;

        if (needRespawn)
        {
            if (stopFlag_.load()) break;
            healthy_.store (false, std::memory_order_relaxed);
            unhealthy = 0;
            wasHealthy = false;

            const int n = restarts_.fetch_add (1) + 1;
            if (n > kMaxRestarts)
            {
                log ("BridgeSupervisor: bridge exited/unresponsive " + std::to_string (n)
                     + " times in a row — giving up auto-restart");
                // A visible terminal state: no port, no child, and the launcher is told so its URL
                // list and status follow (it used to read "starting on port N…" for ever).
                killChild();
                removePidFile();
                childAlive_.store (false, std::memory_order_relaxed);
                port_.store (0, std::memory_order_relaxed);
                gaveUp_.store (true, std::memory_order_relaxed);
                if (onPortChanged_) onPortChanged_ (0);
                break;
            }
            log ("BridgeSupervisor: (re)starting bridge child (" + std::to_string (n) + "/" + std::to_string (kMaxRestarts) + ")");

            killChild();   // reap handles from the dead/killed child
            sleepMs (kRestartBackoffMs);
            if (stopFlag_.load()) break;

            const int prevPort = port();
            const int p = pickFreePort (cfg_.preferredPort, cfg_.bindHost);
            port_.store (p, std::memory_order_relaxed);
            if (p <= 0 || ! spawnChild())
            {
                log ("BridgeSupervisor: respawn failed");
                sleepMs (kPollMs);
                continue;
            }
            if (p != prevPort && onPortChanged_)
                onPortChanged_ (p);   // the launcher URLs must follow the new port
            continue;
        }

        sleepMs (kPollMs);
    }
}

//==============================================================================
// The child's environment is BUILT, never applied to this process: it runs on the supervisor thread
// while CoreAudio / WASAPI / libc threads call getenv(), and setenv() may realloc `environ` under
// them (review 2026-10-28). The parent reads none of these variables itself — NEXUS_METERS_NAME,
// which MeterShm reads at the first setSampleRate, is a caller concern: whoever sets Config::metersName
// must also have it in the parent's own environment before audio opens (the launcher sets neither).
namespace
{
    using EnvOverrides = std::vector<std::pair<std::string, std::string>>;

    EnvOverrides bridgeEnvOverrides (const BridgeSupervisor::Config& cfg, int port)
    {
        // Empty is treated as loopback rather than "bind everything": a config-reading bug must fail
        // CLOSED, never expose the box.
        const std::string host = cfg.bindHost.empty() ? std::string ("127.0.0.1") : cfg.bindHost;
        EnvOverrides e;
        e.emplace_back ("BRIDGE_LISTEN",    host + ":" + std::to_string (port));
        e.emplace_back ("NATIVE_CTRL_ADDR", cfg.ctrlAddr);
        e.emplace_back ("NEXUS_PLATFORM",   "desktop");                       // → /api/capabilities routing=true
        // Story 7.5 second review (2026-10-29): the appliance's USB-gadget subnets must NOT count as
        // "physically present" on a PC — a home LAN in 192.168.7.0/24 is a LAN. The bridge already
        // drops them when NEXUS_PLATFORM is not the appliance; this makes it explicit either way.
        e.emplace_back ("NEXUS_PAIRING_CIDRS", "none");
        e.emplace_back ("NEXUS_SYSTEM_LOOPBACK", cfg.systemLoopbackSupported ? "1" : "0");
        if (! cfg.staticDir.empty())      e.emplace_back ("STATIC_DIR",        nxdesk::pathToUtf8 (cfg.staticDir));
        if (! cfg.sampleTowerDir.empty()) e.emplace_back ("SAMPLETOWER_DIR",   nxdesk::pathToUtf8 (cfg.sampleTowerDir));
        if (! cfg.metersName.empty())     e.emplace_back ("NEXUS_METERS_NAME", cfg.metersName);
        // Where auth.json lives — same directory the bridge reads midi-map.json from. Left UNSET when
        // empty so the Bela keeps /data/nexus/config.
        if (! cfg.configDir.empty())      e.emplace_back ("NEXUS_CONFIG_DIR",  nxdesk::pathToUtf8 (cfg.configDir));
        return e;
    }

    bool keyMatches (const std::string& entry, const std::string& key)
    {
        if (entry.size() <= key.size() || entry[key.size()] != '=') return false;
       #ifdef _WIN32
        for (size_t i = 0; i < key.size(); ++i)
            if (std::toupper ((unsigned char) entry[i]) != std::toupper ((unsigned char) key[i])) return false;
        return true;
       #else
        return entry.compare (0, key.size(), key) == 0;
       #endif
    }
}

//==============================================================================
// D3 — pidfile. Format: three lines — pid, executable path (UTF-8), spawn time (ms since epoch).

void BridgeSupervisor::writePidFile()
{
    if (cfg_.pidFile.empty()) return;
   #ifdef _WIN32
    const long long pid = (long long) procId_;
   #else
    const long long pid = (long long) childPid_;
   #endif
    // The RESOLVED path: the OS reports a live process's executable with symlinks resolved
    // (/tmp → /private/tmp), and a mismatch here would read as "not ours" (review 2026-10-28).
    std::error_code ec;
    fs::path exe = fs::weakly_canonical (cfg_.bridgeBinary, ec);
    if (ec || exe.empty()) exe = cfg_.bridgeBinary;
    std::ostringstream ss;
    ss << pid << "\n" << nxdesk::pathToUtf8 (exe) << "\n" << nowMs() << "\n";
    if (! nxdesk::writeFileAtomic (cfg_.pidFile, ss.str()))
        log ("BridgeSupervisor: could not write " + nxdesk::pathToUtf8 (cfg_.pidFile));
}

void BridgeSupervisor::removePidFile()
{
    if (cfg_.pidFile.empty()) return;
    std::error_code ec;
    fs::remove (cfg_.pidFile, ec);
}

namespace
{
    // The executable path of a live process, or empty if it is gone / unreadable.
    std::string liveExePath (long long pid)
    {
       #if defined(__APPLE__)
        char buf[PROC_PIDPATHINFO_MAXSIZE];
        const int n = proc_pidpath ((pid_t) pid, buf, sizeof buf);
        return n > 0 ? std::string (buf, (size_t) n) : std::string();
       #elif defined(__linux__)
        char buf[4096];
        const std::string link = "/proc/" + std::to_string (pid) + "/exe";
        const auto n = ::readlink (link.c_str(), buf, sizeof buf - 1);
        return n > 0 ? std::string (buf, (size_t) n) : std::string();
       #else
        HANDLE h = OpenProcess (PROCESS_QUERY_LIMITED_INFORMATION, FALSE, (DWORD) pid);
        if (h == nullptr) return {};
        wchar_t wbuf[1024];
        DWORD len = 1024;
        std::string out;
        if (QueryFullProcessImageNameW (h, 0, wbuf, &len))
            out = nxdesk::pathToUtf8 (fs::path (std::wstring (wbuf, len)));
        CloseHandle (h);
        return out;
       #endif
    }

    // Symlinks resolved on both sides (a pidfile written by an older build, a test passing an
    // unresolved path): the OS side already is.
    std::string resolved (const std::string& utf8)
    {
        std::error_code ec;
        const fs::path p = fs::weakly_canonical (nxdesk::pathFromUtf8 (utf8), ec);
        return (ec || p.empty()) ? utf8 : nxdesk::pathToUtf8 (p);
    }

    bool samePath (const std::string& a0, const std::string& b0)
    {
        const std::string a = resolved (a0), b = resolved (b0);
       #ifdef _WIN32
        if (a.size() != b.size()) return false;
        for (size_t i = 0; i < a.size(); ++i)
        {
            const char x = (char) std::tolower ((unsigned char) a[i]), y = (char) std::tolower ((unsigned char) b[i]);
            if ((x == '/' || x == '\\') && (y == '/' || y == '\\')) continue;
            if (x != y) return false;
        }
        return true;
       #else
        return a == b;
       #endif
    }
}

void BridgeSupervisor::killStaleFromPidFile()
{
    if (cfg_.pidFile.empty()) return;
    std::string text;
    if (! nxdesk::readFile (cfg_.pidFile, text)) return;

    std::istringstream in (text);
    std::string pidLine, exeLine;
    std::getline (in, pidLine);
    std::getline (in, exeLine);
    // Tolerate CRLF: a pidfile written through a text-mode stream on Windows carries '\r' before each
    // '\n', and a stray '\r' in exeLine would silently defeat samePath() (found under Wine, 2026-10-27).
    for (std::string* l : { &pidLine, &exeLine })
        while (! l->empty() && (l->back() == '\r' || l->back() == ' ')) l->pop_back();
    const long long pid = std::atoll (pidLine.c_str());
    if (pid <= 1 || exeLine.empty()) { removePidFile(); return; }

    const std::string live = liveExePath (pid);
    if (live.empty() || ! samePath (live, exeLine))
    {
        removePidFile();   // gone, or the pid was recycled by something else — not ours to touch
        return;
    }

    log ("BridgeSupervisor: killing stale bridge pid " + std::to_string (pid) + " from " + nxdesk::pathToUtf8 (cfg_.pidFile));
   #ifdef _WIN32
    HANDLE h = OpenProcess (PROCESS_TERMINATE | SYNCHRONIZE, FALSE, (DWORD) pid);
    if (h != nullptr)
    {
        TerminateProcess (h, 0);
        WaitForSingleObject (h, 2000);
        CloseHandle (h);
    }
   #else
    ::kill (-(pid_t) pid, SIGTERM);   // the group we gave it at spawn
    ::kill ((pid_t) pid, SIGTERM);    // and the pid itself, in case setpgid never took
    // "Gone" = no live executable behind the pid any more. Not kill(pid, 0): a terminated child whose
    // parent has not reaped it yet (a zombie) still answers that, and the grace loop would run out.
    bool gone = false;
    for (int i = 0; i < 20 && ! gone; ++i)
    {
        sleepMs (100);
        gone = liveExePath (pid).empty();
    }
    if (! gone)
    {
        ::kill (-(pid_t) pid, SIGKILL);
        ::kill ((pid_t) pid, SIGKILL);
    }
   #endif
    removePidFile();
}

#ifdef _WIN32
//==============================================================================
bool BridgeSupervisor::spawnChild()
{
    std::error_code ec;
    if (! fs::is_regular_file (cfg_.bridgeBinary, ec))
    {
        log ("BridgeSupervisor: bridge binary not found: " + nxdesk::pathToUtf8 (cfg_.bridgeBinary));
        return false;
    }

    // The child's environment block: this process's own, minus the keys we set, plus ours. Built
    // here, handed to CreateProcessW (CREATE_UNICODE_ENVIRONMENT); the parent's environment is untouched.
    std::wstring envBlock;
    {
        const EnvOverrides over = bridgeEnvOverrides (cfg_, port());
        if (wchar_t* base = GetEnvironmentStringsW())
        {
            for (const wchar_t* p = base; *p; p += std::wcslen (p) + 1)
            {
                const std::string entry = nxdesk::pathToUtf8 (fs::path (p));
                bool overridden = false;
                for (const auto& kv : over) if (keyMatches (entry, kv.first)) { overridden = true; break; }
                if (! overridden) { envBlock += p; envBlock.push_back (L'\0'); }
            }
            FreeEnvironmentStringsW (base);
        }
        for (const auto& kv : over)
        {
            envBlock += nxdesk::pathFromUtf8 (kv.first + "=" + kv.second).wstring();
            envBlock.push_back (L'\0');
        }
        envBlock.push_back (L'\0');
    }

    // Job Object with KILL_ON_JOB_CLOSE: the host holds the only handle, so if the host dies — even a
    // hard crash — the OS closes the handle and kills the bridge. Every step is checked: a silent
    // failure here would defeat orphan cleanup with no trace.
    HANDLE job = CreateJobObjectW (nullptr, nullptr);
    if (job == nullptr)
        log ("BridgeSupervisor: CreateJobObject failed (err " + std::to_string (GetLastError()) + ") — orphan cleanup NOT guaranteed if the host crashes");
    else
    {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION jeli {};
        jeli.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if (! SetInformationJobObject (job, JobObjectExtendedLimitInformation, &jeli, sizeof (jeli)))
            log ("BridgeSupervisor: SetInformationJobObject failed (err " + std::to_string (GetLastError()) + ") — KILL_ON_JOB_CLOSE not set");
    }

    std::wstring cmd = L"\"" + cfg_.bridgeBinary.wstring() + L"\"";   // mutable buffer for CreateProcessW
    cmd.push_back (L'\0');

    // The child's stdout/stderr land in the host log (AC 9; closes deferred-work.md:262-267). Handle
    // inheritance is restricted to THAT one handle (PROC_THREAD_ATTRIBUTE_HANDLE_LIST): with plain
    // bInheritHandles=TRUE the child would also inherit the ControlServer's :51099 listener socket,
    // and an orphaned bridge would keep the port bound against the next host.
    STARTUPINFOEXW si {};
    si.StartupInfo.cb = sizeof (si);
    BOOL inherit = FALSE;
    HANDLE logHandle = (HANDLE) nxdesk::logInheritableStdHandle();
    std::vector<unsigned char> attrBuf;
    if (logHandle != nullptr)
    {
        si.StartupInfo.dwFlags    = STARTF_USESTDHANDLES;
        si.StartupInfo.hStdInput  = INVALID_HANDLE_VALUE;
        si.StartupInfo.hStdOutput = logHandle;
        si.StartupInfo.hStdError  = logHandle;
        SIZE_T size = 0;
        InitializeProcThreadAttributeList (nullptr, 1, 0, &size);
        attrBuf.resize (size);
        si.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST> (attrBuf.data());
        if (InitializeProcThreadAttributeList (si.lpAttributeList, 1, 0, &size)
            && UpdateProcThreadAttribute (si.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, &logHandle, sizeof (HANDLE), nullptr, nullptr))
            inherit = TRUE;
        else
        {
            log ("BridgeSupervisor: handle-list attribute failed (err " + std::to_string (GetLastError()) + ") — child output not captured");
            si.StartupInfo.dwFlags = 0;
            si.lpAttributeList = nullptr;
        }
    }
    PROCESS_INFORMATION pi {};

    // CREATE_SUSPENDED so we can assign the job BEFORE the child runs. CREATE_NO_WINDOW keeps the
    // console bridge headless.
    const DWORD flags = CREATE_SUSPENDED | CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT | (si.lpAttributeList ? EXTENDED_STARTUPINFO_PRESENT : 0);
    const BOOL ok = CreateProcessW (nullptr, cmd.data(), nullptr, nullptr, inherit, flags, (LPVOID) envBlock.data(), nullptr, &si.StartupInfo, &pi);
    const DWORD createErr = GetLastError();
    if (si.lpAttributeList) DeleteProcThreadAttributeList (si.lpAttributeList);
    if (! ok)
    {
        log ("BridgeSupervisor: CreateProcess failed (err " + std::to_string (createErr) + ")");
        if (job) CloseHandle (job);
        return false;
    }

    if (job != nullptr && ! AssignProcessToJobObject (job, pi.hProcess))
        log ("BridgeSupervisor: AssignProcessToJobObject failed (err " + std::to_string (GetLastError()) + ") — bridge is outside the job");

    ResumeThread (pi.hThread);
    CloseHandle (pi.hThread);

    jobHandle_  = job;
    procHandle_ = pi.hProcess;
    procId_     = pi.dwProcessId;
    spawnedAtMs_ = nowMs();
    childAlive_.store (true, std::memory_order_relaxed);
    writePidFile();
    log ("BridgeSupervisor: bridge started (pid " + std::to_string (procId_) + ", " + baseUrl() + ")");
    return true;
}

bool BridgeSupervisor::childProcessAlive()
{
    if (procHandle_ == nullptr) return false;
    return WaitForSingleObject ((HANDLE) procHandle_, 0) == WAIT_TIMEOUT;
}

void BridgeSupervisor::killChild()
{
    if (procHandle_ != nullptr)
    {
        TerminateProcess ((HANDLE) procHandle_, 0);
        WaitForSingleObject ((HANDLE) procHandle_, 2000);
        CloseHandle ((HANDLE) procHandle_);
        procHandle_ = nullptr;
    }
    if (jobHandle_ != nullptr)   // closing the job also enforces KILL_ON_JOB_CLOSE
    {
        CloseHandle ((HANDLE) jobHandle_);
        jobHandle_ = nullptr;
    }
    procId_ = 0;
}

#else
//==============================================================================
bool BridgeSupervisor::spawnChild()
{
    std::error_code ec;
    if (! fs::is_regular_file (cfg_.bridgeBinary, ec))
    {
        log ("BridgeSupervisor: bridge binary not found: " + nxdesk::pathToUtf8 (cfg_.bridgeBinary));
        return false;
    }

    // Everything the child needs is materialised BEFORE fork: nothing between fork and execve may
    // allocate (another thread in this multithreaded host could hold the malloc lock at fork time).
    // The environment: ours minus the keys we set, plus ours — read here, never written back.
    const std::string execPath = cfg_.bridgeBinary.string();
    std::vector<std::string> envStore;
    {
        const EnvOverrides over = bridgeEnvOverrides (cfg_, port());
        for (char** p = environ; p != nullptr && *p != nullptr; ++p)
        {
            bool overridden = false;
            for (const auto& kv : over) if (keyMatches (*p, kv.first)) { overridden = true; break; }
            if (! overridden) envStore.emplace_back (*p);
        }
        for (const auto& kv : over) envStore.push_back (kv.first + "=" + kv.second);
    }
    std::vector<char*> envp;
    for (auto& s : envStore) envp.push_back (s.data());
    envp.push_back (nullptr);
    // The descriptor ceiling, read here too (getrlimit is not on the async-signal-safe list).
    int maxFd = 1024;
    {
        struct rlimit rl {};
        if (getrlimit (RLIMIT_NOFILE, &rl) == 0 && rl.rlim_cur != RLIM_INFINITY)
            maxFd = (int) std::min<rlim_t> (rl.rlim_cur, 65536);
        maxFd = std::max (maxFd, 1024);
    }

    const pid_t pid = fork();
    if (pid < 0)
    {
        log ("BridgeSupervisor: fork failed");
        return false;
    }
    if (pid == 0)
    {
        // --- child --- async-signal-safe only from here (no malloc, no logging).
        setpgid (0, 0);                       // own process group → group-kill on host exit
       #if defined(__linux__)
        prctl (PR_SET_PDEATHSIG, SIGKILL);    // kernel kills us if the host dies (Linux only)
       #endif
        // Close every descriptor above stderr, up to the process's ceiling: the child must not
        // inherit the ControlServer's :51099 listener (an orphaned bridge would then keep that port
        // bound against the next host), the log pipe's read end, or anything else. fd 1/2 stay —
        // they ARE the host log.
        for (int fd = 3; fd < maxFd; ++fd) ::close (fd);
        char* const argv[] = { const_cast<char*> (execPath.c_str()), nullptr };
        execve (execPath.c_str(), argv, envp.data());
        _exit (127);                          // exec failed
    }

    // --- parent --- set the group from this side too, to close the race where the parent reaches
    // kill(-pid) before the child has run its own setpgid.
    setpgid (pid, pid);
    childPid_ = pid;
    spawnedAtMs_ = nowMs();
    childAlive_.store (true, std::memory_order_relaxed);
    writePidFile();
    log ("BridgeSupervisor: bridge started (pid " + std::to_string (pid) + ", " + baseUrl() + ")");
    return true;
}

bool BridgeSupervisor::childProcessAlive()
{
    if (childPid_ <= 0) return false;
    int status = 0;
    errno = 0;
    const pid_t r = waitpid (childPid_, &status, WNOHANG);
    if (r == 0)               return true;                        // still running
    if (r == childPid_)     { childPid_ = -1; return false; }     // reaped → dead
    if (errno == EINTR)       return true;                        // transient → alive
    childPid_ = -1;           // ECHILD/other: no such child → dead, and the pid must not be signalled again
    return false;             // (a later kill(-pid) would hit whoever recycled the group — review 2026-10-28)
}

void BridgeSupervisor::killChild()
{
    if (childPid_ > 0)
    {
        const pid_t pid = childPid_;      // capture before the grace loop can clobber childPid_
        ::kill (-pid, SIGTERM);           // whole process group
        for (int i = 0; i < 20 && childProcessAlive(); ++i)
            sleepMs (100);
        if (childPid_ > 0)                // childProcessAlive() sets -1 on reap
        {
            ::kill (-pid, SIGKILL);
            int status = 0;
            waitpid (pid, &status, 0);    // reap the SPECIFIC pid — never waitpid(-1)
        }
        childPid_ = -1;
    }
}
#endif
