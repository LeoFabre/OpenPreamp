// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// desktop/src/Settings.cpp — see Settings.h.
#include "Settings.h"
#include "Log.h"

#include "dsp/sampletower/json.hpp"   // nlohmann::json, already vendored by the engine

#include <cstdlib>
#include <fstream>
#include <sstream>
#include <system_error>

#ifdef _WIN32
 #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
 #endif
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
#else
 #include <sys/stat.h>
 #include <pwd.h>
 #include <unistd.h>
#endif

namespace fs = std::filesystem;

namespace nxdesk {

std::string pathToUtf8(const fs::path& p)
{
   #ifdef _WIN32
    const std::wstring w = p.wstring();
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int) w.size(), nullptr, 0, nullptr, nullptr);
    std::string s((size_t) n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int) w.size(), s.data(), n, nullptr, nullptr);
    return s;
   #else
    return p.string();
   #endif
}

fs::path pathFromUtf8(const std::string& s)
{
   #ifdef _WIN32
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int) s.size(), nullptr, 0);
    std::wstring w((size_t) n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int) s.size(), w.data(), n);
    return fs::path(w);
   #else
    return fs::path(s);
   #endif
}

namespace paths {

fs::path home()
{
   #ifdef _WIN32
    if (const wchar_t* p = _wgetenv(L"USERPROFILE"); p && *p) return fs::path(p);
    return fs::path(L"C:\\");
   #else
    if (const char* h = std::getenv("HOME"); h && *h) return fs::path(h);
    if (const passwd* pw = getpwuid(getuid()); pw && pw->pw_dir) return fs::path(pw->pw_dir);
    return fs::path("/tmp");
   #endif
}

fs::path appDataRoot()
{
   #ifdef _WIN32
    if (const wchar_t* p = _wgetenv(L"LOCALAPPDATA"); p && *p) return fs::path(p) / L"OpenPreamp";
    return home() / L"AppData" / L"Local" / L"OpenPreamp";
   #else
    return home() / "Library" / "Application Support" / "OpenPreamp";
   #endif
}

bool ensureAppDataRoot()
{
    std::error_code ec;
    const fs::path root = appDataRoot();
    fs::create_directories(root, ec);
    if (ec) { log("Settings: cannot create " + pathToUtf8(root) + ": " + ec.message()); return false; }
   #ifndef _WIN32
    ::chmod(root.c_str(), S_IRWXU);   // 0700: auth.json lives one level below
   #endif
    fs::create_directories(logsDir(), ec);
    return !ec;
}

fs::path configDir()      { return appDataRoot() / "config"; }
fs::path settingsFile()   { return appDataRoot() / "settings.json"; }
fs::path patchbayFile()   { return appDataRoot() / "patchbay.json"; }
fs::path pidFile()        { return appDataRoot() / "bridge.pid"; }
fs::path logsDir()        { return appDataRoot() / "logs"; }
fs::path sampleTowerDir() { return home() / "SampleTower"; }

} // namespace paths

bool readFile(const fs::path& file, std::string& out)
{
    std::ifstream in(file, std::ios::binary);
    if (!in) return false;
    std::ostringstream ss;
    ss << in.rdbuf();
    out = ss.str();
    return true;
}

bool writeFileAtomic(const fs::path& file, const std::string& content)
{
    std::error_code ec;
    fs::create_directories(file.parent_path(), ec);
    const fs::path tmp = file.parent_path() / (file.filename().string() + ".tmp");
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) { log("Settings: could not write " + pathToUtf8(tmp)); return false; }
        out << content;
        if (!out) { log("Settings: short write to " + pathToUtf8(tmp)); return false; }
    }
    fs::rename(tmp, file, ec);   // atomic replace on POSIX; MoveFileEx(REPLACE_EXISTING) on Windows
    if (ec)
    {
        log("Settings: could not replace " + pathToUtf8(file) + " (" + ec.message() + ")");
        fs::remove(tmp, ec);
        return false;
    }
    return true;
}

Settings loadSettings()
{
    Settings s;
    std::string text;
    const fs::path f = paths::settingsFile();
    if (!readFile(f, text))
        return s;   // first launch: defaults (loopback, no input, default output)

    nlohmann::json j = nlohmann::json::parse(text, nullptr, /*allow_exceptions*/ false);
    if (j.is_discarded() || !j.is_object())
    {
        log("Settings: " + pathToUtf8(f) + " is not valid JSON — using defaults (network stays closed)");
        return s;
    }
    // Every key is optional and type-checked: a garbled value falls back to the default, which for
    // networkExposed is CLOSED (story 7.5 AC1 — a config-reading bug must never expose the box).
    if (auto it = j.find("networkExposed"); it != j.end() && it->is_boolean()) s.networkExposed = *it;
    if (auto it = j.find("confirmQuit");    it != j.end() && it->is_boolean()) s.confirmQuit    = *it;
    if (auto w = j.find("window"); w != j.end() && w->is_object())
    {
        auto num = [&] (const char* k, int& out) { auto it = w->find(k); if (it == w->end() || !it->is_number_integer()) return false; out = *it; return true; };
        WindowFrame f;
        f.valid = num("x", f.x) && num("y", f.y) && num("w", f.w) && num("h", f.h) && f.w > 0 && f.h > 0;
        if (auto it = w->find("maximized"); it != w->end() && it->is_boolean()) f.maximized = *it;
        if (f.valid) s.window = f;
    }
    if (auto a = j.find("audio"); a != j.end() && a->is_object())
    {
        if (auto it = a->find("api");          it != a->end() && it->is_string())          s.audio.api          = *it;
        if (auto it = a->find("input");        it != a->end() && it->is_string())          s.audio.input        = *it;
        if (auto it = a->find("output");       it != a->end() && it->is_string())          s.audio.output       = *it;
        if (auto it = a->find("sampleRate");   it != a->end() && it->is_number_unsigned()) s.audio.sampleRate   = *it;
        if (auto it = a->find("bufferFrames"); it != a->end() && it->is_number_unsigned()) s.audio.bufferFrames = *it;
    }
    return s;
}

bool saveSettings(const Settings& s)
{
    nlohmann::json j;
    j["schema_version"] = 1;
    j["networkExposed"] = s.networkExposed;
    j["confirmQuit"]    = s.confirmQuit;
    if (s.window.valid)
        j["window"] = { { "x", s.window.x }, { "y", s.window.y }, { "w", s.window.w }, { "h", s.window.h },
                        { "maximized", s.window.maximized } };
    j["audio"] = { { "api", s.audio.api }, { "input", s.audio.input }, { "output", s.audio.output },
                   { "sampleRate", s.audio.sampleRate }, { "bufferFrames", s.audio.bufferFrames } };
    return writeFileAtomic(paths::settingsFile(), j.dump(2) + "\n");
}

} // namespace nxdesk
