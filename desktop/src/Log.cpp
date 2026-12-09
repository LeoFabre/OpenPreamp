// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// desktop/src/Log.cpp — see Log.h.
#include "Log.h"

#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <ctime>
#include <mutex>
#include <string>
#include <system_error>
#include <thread>

#ifdef _WIN32
 #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
 #endif
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
 #include <io.h>
 #include <fcntl.h>
#else
 #include <unistd.h>
#endif

namespace fs = std::filesystem;

namespace nxdesk {
namespace {

std::mutex   gMx;
FILE*        gFile = nullptr;
fs::path     gPath;
size_t       gBytes = 0;
bool         gShutdown = false;   // shutdownFileLog() ran: nowhere safe to write any more
constexpr size_t kMaxBytes = 2 * 1024 * 1024;
constexpr int    kKeep     = 3;   // openpreamp.log, .1, .2

int          gPipeR = -1, gPipeW = -1, gSavedOut = -1, gSavedErr = -1;
std::thread  gDrain;
#ifdef _WIN32
HANDLE       gInheritable = nullptr;
#endif
// Written into the pipe by shutdownFileLog() so the drain thread returns even if a stray holder of
// the write end keeps it from seeing EOF; the thread is then JOINED, never detached (review 2026-10-28).
constexpr const char* kDrainStop = "\x1b[nxlog-stop]";

FILE* openLogFile()
{
   #ifdef _WIN32
    return _wfopen(gPath.wstring().c_str(), L"ab");
   #else
    return std::fopen(gPath.c_str(), "ab");
   #endif
}

std::string stamp()
{
    using namespace std::chrono;
    const auto now = system_clock::now();
    const std::time_t t = system_clock::to_time_t(now);
    const int ms = (int) (duration_cast<milliseconds>(now.time_since_epoch()).count() % 1000);
    std::tm tm {};
   #ifdef _WIN32
    localtime_s(&tm, &t);
   #else
    localtime_r(&t, &tm);
   #endif
    char buf[40];
    std::snprintf(buf, sizeof buf, "%04d-%02d-%02d %02d:%02d:%02d.%03d ",
                  tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec, ms);
    return buf;
}

// Caller holds gMx.
void rotateLocked()
{
    if (gFile) { std::fclose(gFile); gFile = nullptr; }
    std::error_code ec;
    for (int i = kKeep - 1; i >= 1; --i)
    {
        // Suffixes appended to the NATIVE path: going through string() on Windows narrows to the
        // ANSI code page, and a user name outside it mangled the target (review 2026-10-28).
        fs::path from = gPath, to = gPath;
        if (i > 1) from += "." + std::to_string(i - 1);
        to += "." + std::to_string(i);
        if (fs::exists(from, ec)) fs::rename(from, to, ec);
    }
    gFile = openLogFile();   // may fail (disk full, AV lock): writeLocked() retries at the next line
    gBytes = 0;
}

// Caller holds gMx. `line` has no trailing newline.
void writeLocked(const std::string& line)
{
    const std::string out = stamp() + line + "\n";
    if (gFile == nullptr && !gPath.empty() && !gShutdown)
    {
        gFile = openLogFile();   // a rotation whose reopen failed: try again rather than stay silent
        if (gFile) gBytes = 0;
    }
    if (gFile == nullptr)
    {
        if (gPipeW >= 0) return;   // fd 2 IS our own pipe: writing there would loop
        // Not initialised (tests) or shutdown done: stderr.
        std::fputs(out.c_str(), stderr);
        std::fflush(stderr);
        return;
    }
    std::fwrite(out.data(), 1, out.size(), gFile);
    std::fflush(gFile);
    gBytes += out.size();
    if (gBytes > kMaxBytes) rotateLocked();
}

void drainLoop()
{
    std::string pending;
    char buf[4096];
    for (;;)
    {
       #ifdef _WIN32
        const int n = _read(gPipeR, buf, sizeof buf);
       #else
        const auto n = ::read(gPipeR, buf, sizeof buf);
       #endif
        if (n <= 0) break;
        pending.append(buf, (size_t) n);
        size_t nl;
        bool stop = false;
        while ((nl = pending.find('\n')) != std::string::npos)
        {
            std::string line = pending.substr(0, nl);
            if (!line.empty() && line.back() == '\r') line.pop_back();
            pending.erase(0, nl + 1);
            if (line == kDrainStop) { stop = true; break; }
            std::lock_guard<std::mutex> lk(gMx);
            if (gFile) writeLocked(line);
        }
        if (stop) { pending.clear(); break; }
    }
    if (!pending.empty())
    {
        std::lock_guard<std::mutex> lk(gMx);
        if (gFile) writeLocked(pending);
    }
}

} // namespace

void log(const std::string& line)
{
    std::lock_guard<std::mutex> lk(gMx);
    if (gShutdown) return;   // nowhere safe to write any more
    writeLocked(line);
}

void logf(const char* fmt, ...)
{
    char buf[2048];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    log(buf);
}

bool initFileLog(const fs::path& dir)
{
    std::lock_guard<std::mutex> lk(gMx);
    if (gFile) return true;
    std::error_code ec;
    fs::create_directories(dir, ec);
    gPath = dir / "openpreamp.log";
    gFile = openLogFile();
    if (gFile == nullptr) { gPath.clear(); return false; }
    gBytes = (size_t) (fs::exists(gPath, ec) ? fs::file_size(gPath, ec) : 0);
    writeLocked("---- OpenPreamp host log opened ----");

    // Capture fd 1/2: ControlServer and the engine speak through fprintf(stderr), and the bridge
    // child inherits these descriptors.
    int fds[2] = { -1, -1 };
   #ifdef _WIN32
    if (_pipe(fds, 65536, _O_BINARY | _O_NOINHERIT) == 0)
    {
        gPipeR = fds[0]; gPipeW = fds[1];
        HANDLE w = (HANDLE) _get_osfhandle(gPipeW);
        if (!DuplicateHandle(GetCurrentProcess(), w, GetCurrentProcess(), &gInheritable, 0, TRUE, DUPLICATE_SAME_ACCESS))
            gInheritable = nullptr;
        // GUI subsystem: the CRT binds stdout/stderr to no descriptor at all (_fileno == -2), so a
        // _dup2 onto fd 1/2 would leave fprintf(stderr, …) going nowhere (review 2026-10-28).
        // freopen gives each stream a real descriptor first; the dup2 then targets THAT one.
        FILE* f = nullptr;
        if (_fileno(stdout) < 0) freopen_s(&f, "NUL", "w", stdout);
        if (_fileno(stderr) < 0) freopen_s(&f, "NUL", "w", stderr);
        const int fo = _fileno(stdout), fe = _fileno(stderr);
        if (fo >= 0) { gSavedOut = _dup(fo); _dup2(gPipeW, fo); }
        if (fe >= 0) { gSavedErr = _dup(fe); _dup2(gPipeW, fe); }
        std::setvbuf(stdout, nullptr, _IONBF, 0);
        std::setvbuf(stderr, nullptr, _IONBF, 0);
    }
   #else
    if (::pipe(fds) == 0)
    {
        gPipeR = fds[0]; gPipeW = fds[1];
        gSavedOut = ::dup(1); gSavedErr = ::dup(2);
        ::dup2(gPipeW, 1); ::dup2(gPipeW, 2);
        std::setvbuf(stdout, nullptr, _IONBF, 0);
        std::setvbuf(stderr, nullptr, _IONBF, 0);
    }
   #endif
    if (gPipeR >= 0) gDrain = std::thread(drainLoop);
    return true;
}

void shutdownFileLog()
{
    {
        std::lock_guard<std::mutex> lk(gMx);
        if (gFile) writeLocked("---- OpenPreamp host log closed ----");
        gShutdown = true;
        if (gPipeW >= 0)
        {
            // The stop line makes the drain thread return even if some stray holder of the write
            // end (none is known: the child is already gone) keeps EOF from arriving; then the
            // original descriptors go back and our copy of the write end closes.
            const std::string stop = std::string(kDrainStop) + "\n";
           #ifdef _WIN32
            _write(gPipeW, stop.data(), (unsigned) stop.size());
            if (gSavedOut >= 0) _dup2(gSavedOut, _fileno(stdout));
            if (gSavedErr >= 0) _dup2(gSavedErr, _fileno(stderr));
            _close(gPipeW);
            if (gInheritable) { CloseHandle(gInheritable); gInheritable = nullptr; }
           #else
            (void) !::write(gPipeW, stop.data(), stop.size());
            if (gSavedOut >= 0) ::dup2(gSavedOut, 1);
            if (gSavedErr >= 0) ::dup2(gSavedErr, 2);
            ::close(gPipeW);
           #endif
            gPipeW = -1;
        }
    }
    if (gDrain.joinable())
        gDrain.join();   // bounded by the stop line above; a detached thread would outlive these statics
    std::lock_guard<std::mutex> lk(gMx);
    if (gFile) { std::fclose(gFile); gFile = nullptr; }
    if (gPipeR >= 0)
    {
       #ifdef _WIN32
        _close(gPipeR);
       #else
        ::close(gPipeR);
       #endif
        gPipeR = -1;
    }
}

#ifdef _WIN32
void* logInheritableStdHandle() { return gInheritable; }
#endif

} // namespace nxdesk
