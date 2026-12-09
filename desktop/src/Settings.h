// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#pragma once
// desktop/src/Settings.h — the host's app-data root, its per-OS paths (story 7-10 D4) and the
// app's settings file. No iPlug2, no engine: plain C++17 + std::filesystem.
//
// ONE root per OS, two subfolders:
//   root            %LOCALAPPDATA%\OpenPreamp\      ~/Library/Application Support/OpenPreamp/
//   root/config     NEXUS_CONFIG_DIR for the bridge (auth.json, midi-map.json) — created by the BRIDGE
//   root/logs       the rotating host log (Log.h)
//   root/settings.json, root/patchbay.json, root/bridge.pid
// Local, not Roaming, on Windows: auth.json is a credential file and a domain profile replicates
// Roaming to a network share (story 7.5 review). The three 7.1-era locations (NexusPreamp/,
// NexusPreampDesktop.settings, nexus-preamp/config) are not migrated (rebrand D7).

#include <filesystem>
#include <string>

namespace nxdesk {

struct AudioChoice
{
    std::string api;           // RtAudio API key ("core", "wasapi", "asio", "ds"); empty = platform default
    std::string input;         // input device name; EMPTY = no input (the default: no laptop-mic howl)
    std::string output;        // output device name; empty = the system default output
    unsigned    sampleRate   = 48000;   // snapped to 44100/48000 at open time
    unsigned    bufferFrames = 256;
};

// The WebView window's frame (story 7-11), in the OS's own screen coordinates (macOS: points from the
// bottom-left of the main screen; Windows: the normal-position rect of GetWindowPlacement). Restored
// only when it still lands on a connected screen.
struct WindowFrame
{
    bool valid = false;
    int  x = 0, y = 0, w = 0, h = 0;
    bool maximized = false;   // Windows only; macOS keeps the zoomed frame itself
};

struct Settings
{
    bool        networkExposed = false;   // story 7.5: 0.0.0.0 only when deliberately flipped
    bool        confirmQuit    = true;    // story 7-11: closing / quitting the WebView window asks first
    AudioChoice audio;                    // persisted device choice (absorbs deferred-work.md:24)
    WindowFrame window;                   // story 7-11: where the WebView window was when the app quit
};

namespace paths {
std::filesystem::path home();
std::filesystem::path appDataRoot();
bool                  ensureAppDataRoot();   // creates root (0700) and root/logs; false on failure
std::filesystem::path configDir();           // root/config — handed to the bridge, NOT created here
std::filesystem::path settingsFile();
std::filesystem::path patchbayFile();
std::filesystem::path pidFile();
std::filesystem::path logsDir();
std::filesystem::path sampleTowerDir();      // ~/SampleTower (SAMPLETOWER_DIR)
}

std::string           pathToUtf8(const std::filesystem::path& p);
std::filesystem::path pathFromUtf8(const std::string& s);

// Write `content` to `file` via a sibling .tmp + rename, so a torn write never leaves a half file
// (same discipline as patchbay.json and POST /api/midi/map). Creates the parent directory.
bool writeFileAtomic(const std::filesystem::path& file, const std::string& content);
bool readFile(const std::filesystem::path& file, std::string& out);

Settings loadSettings();              // missing / invalid → defaults (logged), never throws
bool     saveSettings(const Settings& s);

} // namespace nxdesk
