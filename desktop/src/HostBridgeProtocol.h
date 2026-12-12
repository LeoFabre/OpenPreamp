// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#pragma once
// desktop/src/HostBridgeProtocol.h — the message contract between the web app and the desktop host,
// over the WebView's own channel (story 7-11, spec D5). Mirror: webapp/frontend/src/lib/desktopHost.ts.
// Bump kVersion on ANY change, on both sides (the SurfaceProtocol.h rule).
//
// Why the WebView channel and not a bridge route: a bridge route is reachable from the network as
// soon as the box is exposed; this channel only exists inside the local window. A remote browser can
// never change the sound card or open the PC to the network.
//
//   SPA -> host   IPlugSendMsg({op, ...})   (iPlug2 injects IPlugSendMsg at document start, which is
//                                             also how the SPA knows it runs in the desktop window)
//     hello                                  -> a `state`
//     audio.list    {api}                    -> a `devices` (api "" = the current one)
//     audio.set     {api,input,output,sampleRate,bufferFrames}   opens the device, pushes `state`s
//     network.set   {open}                   restarts the bridge on 0.0.0.0 / 127.0.0.1
//     settings.set  {confirmQuit}
//     openExternal  {url}                    http(s) only, to the system browser
//     quit                                   the same confirmation as the close button
//     update.check                           "Check for updates" (state.app.updater says it exists)
//     retry                                  the local start page's button (the only op it may send)
//
//   host -> SPA   window event 'openpreamp-host', detail {op:'state'|'devices', version, ...}
//
// Pure: no iPlug2, no platform. Tested by tests/HostBridgeTest.cpp.

#include "Settings.h"                 // AudioChoice
#include "AudioEngineHost.h"          // AudioApi, AudioDevice
#include "dsp/sampletower/json.hpp"   // nlohmann::json, vendored by the engine

#include <string>
#include <vector>

namespace nxdesk::hostbridge
{
using json = nlohmann::json;

constexpr int kVersion = 2;   // 2: update.check + app.updater
constexpr const char* kEvent = "openpreamp-host";

inline const std::vector<unsigned>& sampleRates()  { static const std::vector<unsigned> v { 44100u, 48000u }; return v; }
inline const std::vector<unsigned>& bufferSizes()  { static const std::vector<unsigned> v { 64u, 128u, 256u, 512u, 1024u }; return v; }

enum class Op { Invalid, Unknown, Hello, Retry, AudioList, AudioSet, NetworkSet, SettingsSet, OpenExternal, Quit, UpdateCheck };

struct Request
{
    Op          op = Op::Invalid;
    std::string name;            // the op as received (for the log)
    std::string error;           // why it is Invalid
    std::string api;             // audio.list
    AudioChoice audio;           // audio.set
    bool        flag = false;    // network.set open / settings.set confirmQuit
    std::string url;             // openExternal
};

/** Ours = an object with a string "op". Anything else is iPlug2's own protocol. */
inline bool isOurs (const json& j) { return j.is_object() && j.contains ("op") && j["op"].is_string(); }

/** An http(s) URL with no whitespace or control characters: what openExternal may hand the browser. */
inline bool isExternalUrl (const std::string& u)
{
    if (u.size() > 2048) return false;
    if (u.rfind ("http://", 0) != 0 && u.rfind ("https://", 0) != 0) return false;
    for (unsigned char c : u) if (c <= 0x20 || c == 0x7f) return false;
    return u.size() > (u[4] == 's' ? 8u : 7u);
}

/** The page that may drive the host: the web app the host itself loaded, on loopback. */
inline bool isTrustedPage (const std::string& loadedUrl, int port)
{
    return port > 0 && loadedUrl == "http://127.0.0.1:" + std::to_string (port) + "/";
}

namespace detail
{
inline bool str (const json& j, const char* k, std::string& out, std::size_t max = 256)
{
    if (! j.contains (k) || ! j[k].is_string()) return false;
    out = j[k].get<std::string>();
    return out.size() <= max;
}
inline bool boolean (const json& j, const char* k, bool& out)
{
    if (! j.contains (k) || ! j[k].is_boolean()) return false;
    out = j[k].get<bool>();
    return true;
}
inline bool oneOf (const json& j, const char* k, const std::vector<unsigned>& allowed, unsigned& out)
{
    if (! j.contains (k) || ! j[k].is_number_unsigned()) return false;
    const auto v = j[k].get<unsigned long long>();
    for (unsigned a : allowed) if (v == a) { out = a; return true; }
    return false;
}
} // namespace detail

inline Request parse (const json& j)
{
    Request r;
    if (! isOurs (j)) { r.error = "not an object with a string op"; return r; }
    r.name = j["op"].get<std::string>();
    const auto invalid = [&r] (const char* why) { r.op = Op::Invalid; r.error = why; return r; };

    if (r.name == "hello")  { r.op = Op::Hello; return r; }
    if (r.name == "retry")  { r.op = Op::Retry; return r; }
    if (r.name == "quit")   { r.op = Op::Quit;  return r; }
    if (r.name == "update.check") { r.op = Op::UpdateCheck; return r; }
    if (r.name == "audio.list")
    {
        r.op = Op::AudioList;
        if (j.contains ("api") && ! detail::str (j, "api", r.api, 64)) return invalid ("api must be a short string");
        return r;
    }
    if (r.name == "audio.set")
    {
        r.op = Op::AudioSet;
        AudioChoice& c = r.audio;
        if (! detail::str (j, "api", c.api, 64))          return invalid ("api must be a short string");
        if (! detail::str (j, "input", c.input))          return invalid ("input must be a string");
        if (! detail::str (j, "output", c.output))        return invalid ("output must be a string");
        if (! detail::oneOf (j, "sampleRate", sampleRates(), c.sampleRate))     return invalid ("sampleRate must be 44100 or 48000");
        if (! detail::oneOf (j, "bufferFrames", bufferSizes(), c.bufferFrames)) return invalid ("bufferFrames must be 64..1024, a power of two");
        return r;
    }
    if (r.name == "network.set")
    {
        r.op = Op::NetworkSet;
        if (! detail::boolean (j, "open", r.flag)) return invalid ("open must be a boolean");
        return r;
    }
    if (r.name == "settings.set")
    {
        r.op = Op::SettingsSet;
        if (! detail::boolean (j, "confirmQuit", r.flag)) return invalid ("confirmQuit must be a boolean");
        return r;
    }
    if (r.name == "openExternal")
    {
        r.op = Op::OpenExternal;
        if (! detail::str (j, "url", r.url, 2048) || ! isExternalUrl (r.url)) return invalid ("url must be http(s)");
        return r;
    }
    r.op = Op::Unknown;
    return r;
}

//==============================================================================
// host -> SPA

struct AudioState
{
    bool        opening = false;       // the device is being opened (a thread holds it)
    bool        running = false;
    std::string error;                 // why it is not running ("" = no error)
    std::string note;                  // a remark when it opened (a substituted device, a snapped rate)
    AudioChoice choice;                // what the user picked (persisted)
    AudioChoice effective;             // what actually opened
    unsigned    sampleRate = 0, bufferFrames = 0;
    int         inputs = 0, outputs = 0;
    unsigned    xruns = 0;
};

struct State
{
    AudioState               audio;
    bool                     networkExposed = false;
    bool                     networkBusy = false;   // the bridge is restarting
    std::vector<std::string> urls;                  // [0] = this computer, then the network addresses
    bool                     confirmQuit = true;
    std::string              appVersion;
    bool                     updater = false;       // the self-update is compiled in and running
    std::string              about;                 // the desktop-vs-appliance caveat (story 7.1 AC9)
};

inline json choiceJson (const AudioChoice& c)
{
    return { { "api", c.api }, { "input", c.input }, { "output", c.output },
             { "sampleRate", c.sampleRate }, { "bufferFrames", c.bufferFrames } };
}

inline json stateJson (const State& s)
{
    const auto& a = s.audio;
    return {
        { "op", "state" }, { "version", kVersion },
        { "audio", { { "opening", a.opening }, { "running", a.running }, { "error", a.error }, { "note", a.note },
                     { "choice", choiceJson (a.choice) }, { "effective", choiceJson (a.effective) },
                     { "sampleRate", a.sampleRate }, { "bufferFrames", a.bufferFrames },
                     { "inputs", a.inputs }, { "outputs", a.outputs }, { "xruns", a.xruns } } },
        { "network", { { "exposed", s.networkExposed }, { "busy", s.networkBusy }, { "urls", s.urls } } },
        { "settings", { { "confirmQuit", s.confirmQuit } } },
        { "app", { { "version", s.appVersion }, { "about", s.about }, { "updater", s.updater } } },
    };
}

inline json devicesJson (const std::string& api, const std::vector<AudioApi>& apis, const std::vector<AudioDevice>& devices)
{
    json ja = json::array(), jd = json::array();
    for (const auto& x : apis) ja.push_back ({ { "key", x.key }, { "name", x.display } });
    for (const auto& d : devices)
        jd.push_back ({ { "name", d.name }, { "inputs", d.inputs }, { "outputs", d.outputs },
                        { "defaultInput", d.defaultInput }, { "defaultOutput", d.defaultOutput } });
    return { { "op", "devices" }, { "version", kVersion }, { "api", api }, { "apis", ja }, { "devices", jd },
             { "sampleRates", sampleRates() }, { "bufferSizes", bufferSizes() } };
}

/** The script that delivers `detail` to the page. ASCII-only JSON: valid JavaScript whatever it holds. */
inline std::string dispatchScript (const json& detail)
{
    return std::string ("window.dispatchEvent(new CustomEvent('") + kEvent + "',{detail:"
         + detail.dump (-1, ' ', true, json::error_handler_t::replace) + "}))";
}
} // namespace nxdesk::hostbridge
