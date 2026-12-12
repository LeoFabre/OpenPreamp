// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// desktop/src/OpenPreampApp.cpp — see OpenPreampApp.h.
#include "OpenPreampApp.h"
#include "EngineHost.h"
#include "AudioEngineHost.h"   // AudioApi / AudioDevice (no RtAudio include)
#include "Log.h"
#include "Net.h"
#include "Platform.h"
#include "AppHooks.h"
#include "WebPages.h"
#include "HostBridgeProtocol.h"
#include "Updater.h"

#include "IPlug_include_in_plug_src.h"   // MakePlug() for the APP target
#include "resource.h"                    // ID_QUIT

#include <algorithm>
#include <chrono>
#include <cstdlib>   // std::exit (Windows, no WebView2 runtime)

using namespace iplug;
using nxdesk::log;
namespace fs = std::filesystem;

namespace
{

// Story 7.1 AC9: the desktop-vs-appliance caveat. It lives in the About box (app menu).
const char* kCaveat =
    "OpenPreamp — desktop preview. The engine runs at its boot defaults. Routing between your audio "
    "device and the preamp's inputs and outputs is set in the web app (Settings, \"Audio\"): by default the "
    "master output plays on outputs 1/2 and the FX A/B loops are routed INTERNALLY, so even a "
    "2-in/2-out interface hears the FX loops. Your choice is saved on this machine.\n\n"
    "Supported sample rates: 44.1 kHz and 48 kHz (96 kHz is not yet supported).\n\n"
    "Performance: the OpenPreamp appliance (Bela) runs 44.1 kHz / -p16 (0.33 ms) / 0 underruns on an "
    "isolated CPU core with a tuned real-time kernel — a hard contract. This desktop app runs on a "
    "general-purpose OS with no such guarantee: a small buffer size gives lower latency but may "
    "glitch, a larger one is safer. Glitch-free playback here is best-effort and is NOT equivalent to "
    "the appliance."
    "\n\nClosing the window quits OpenPreamp (it asks first). To put it out of the way while it plays, "
    "minimise it."
    ;
}

//==============================================================================
OpenPreampApp::OpenPreampApp (const InstanceInfo& info)
: Plugin (info, MakeConfig (0, 1))
{
    nxdesk::paths::ensureAppDataRoot();
    nxdesk::initFileLog (nxdesk::paths::logsDir());
    log (std::string ("OpenPreamp ") + PLUG_VERSION_STR + " starting; app data root " + nxdesk::pathToUtf8 (nxdesk::paths::appDataRoot()));
   #ifdef _WIN32
    // No WebView2 runtime = no window (spec D2, D6): say so and stop here, before any thread, the engine
    // or the bridge exist.
    if (! nxdesk::platform::ensureWebViewRuntime())
    {
        log ("OpenPreamp: the WebView2 runtime is missing — quitting");
        nxdesk::shutdownFileLog();
        std::exit (1);
    }
   #endif

    settings_ = nxdesk::loadSettings();
    engine_   = std::make_unique<nxdesk::EngineHost>();

    // The in-process control server (:51099) BEFORE the bridge, so the child's control client connects
    // immediately and the web UI drives the engine end-to-end. Same ControlServer render.cpp runs.
    engine_->startControlServer();

    startAudioAsync (settings_.audio, false);   // the window first (story 7-11); the start page waits for the device

    // The bridge child + its URLs. The port-shift callback fires on the supervisor thread.
    bridge_.setOnPortChanged ([this] (int) { post ([this] { urls_ = bridge_.reachableUrls(); rebuildUi(); }); });
    startBridge (currentBindHost());
    urls_ = bridge_.reachableUrls();

   #ifndef NDEBUG
    SetEnableDevTools (true);   // Web Inspector / DevTools in Debug builds only (spec D3)
   #endif
    mEditorInitFunc = [this] { webReady_ = true; loadedUrl_.clear(); localPage_.clear(); showWebPage(); };
}

OpenPreampApp::~OpenPreampApp()
{
    // Workers first (they capture `this` raw), then the bridge (its client must be gone before the
    // control server stops), then the engine side, then the log that captured everyone's stderr.
    nxdesk::hooks::setCloseHandler (nullptr);   // the window is going away for real: stock behaviour
    nxdesk::hooks::setQuitHandler (nullptr);
    nxdesk::hooks::setEndSessionHandler (nullptr);
    shutdownNow();
    nxdesk::shutdownFileLog();
}

void OpenPreampApp::shutdownNow()
{
    if (shutDown_) return;
    shutDown_ = true;
    quitting_.store (true);
    nxdesk::updater::stop();
    if (restartThread_.joinable()) restartThread_.join();
    if (audioThread_.joinable())   audioThread_.join();   // an open still waiting on the OS ends first
    bridge_.stop();
    if (engine_) engine_->shutdown();
    engine_.reset();
    log ("OpenPreamp: clean exit");
}

void OpenPreampApp::ProcessBlock (sample**, sample** outputs, int nFrames)
{
    // Never reached: the APP host runs in no-I/O mode (patch 0007) and the engine has its own stream.
    for (int c = 0; c < NOutChansConnected(); ++c)
        for (int i = 0; i < nFrames; ++i) outputs[c][i] = 0;
}

//==============================================================================
// UI thread marshalling

void OpenPreampApp::post (std::function<void()> fn)
{
    std::lock_guard<std::mutex> lk (queueMx_);
    queue_.push_back (std::move (fn));
}

void OpenPreampApp::OnIdle()
{
    if (draining_) return;   // a modal dialog opened from a queued job pumps the timer: no re-entry
    draining_ = true;
    for (;;)
    {
        std::function<void()> fn;
        {
            std::lock_guard<std::mutex> lk (queueMx_);
            if (queue_.empty()) break;
            fn = std::move (queue_.front());
            queue_.pop_front();
        }
        fn();
    }
    draining_ = false;

    if (! frameRestored_ && parent_ != nullptr)
    {
        // Once, on the first tick with a window (iPlug2 sizes it after OpenWindow, from config.h).
        frameRestored_ = true;
        if (settings_.window.valid)
        {
            const auto& f = settings_.window;
            if (! nxdesk::platform::setWindowFrame (parentWindow(), { f.x, f.y, f.w, f.h, f.maximized }))
                log ("OpenPreamp: the saved window frame is off every screen — default size");
        }
    }
    if (audioBusy()) { if (++idleTicks_ % 25 == 0) refreshStatus(); return; }   // the open thread owns the device

    if (engine_ && engine_->pollCaptureChange())
    {
        log ("OpenPreamp: routing changed from the web app — system-audio capture " + std::string (engine_->audioRunning() ? "refreshed" : "idle"));
    }

    // The audio backend speaks through flags (review 2026-10-28): an error raised on the stream
    // thread, or a stream RtAudio stopped on its own (device unplugged), ends up as a visible status
    // and a closed stream — picking a device in Settings › Audio opens it again.
    if (engine_ && engine_->audioRunning())
    {
        std::string err;
        if (engine_->pollAudioError (err))
            audioError_ = "Audio stopped: " + err + " Pick a device to start it again.";
        else if (! engine_->audioStreamAlive())
            audioError_ = "Audio stopped (device disconnected?). Pick a device to start it again.";
        if (! audioError_.empty())
        {
            log ("Audio: " + audioError_);
            engine_->closeAudio();
            devCacheValid_ = false;   // the device list has probably changed
            rebuildUi();
        }
    }

    // Status (the start page, the web app's Settings › Audio line), about every half second.
    if (++idleTicks_ % 25 == 0)
        refreshStatus();
}

void OpenPreampApp::rebuildUi()
{
    showWebPage();
    pushHostState (false);
}

void OpenPreampApp::setBusy (bool busy)
{
    busy_ = busy;
    post ([this] { rebuildUi(); });
}

void* OpenPreampApp::parentWindow() const
{
    return parent_;
}

bool OpenPreampApp::OnHostRequestingAboutBox()
{
    std::string s = std::string (PLUG_NAME) + " " + PLUG_VERSION_STR + "\n" + PLUG_COPYRIGHT_STR + "\n" + PLUG_URL_STR
                  + "\n\nSource-available under the PolyForm Shield License 1.0.0.\n\n" + kCaveat;
   #ifdef OPENPREAMP_ASIO_ENABLED
    s += "\n\nASIO is a trademark of Steinberg Media Technologies GmbH, registered in Europe and other countries.";
   #endif
    nxdesk::platform::alert (parentWindow(), std::string ("About ") + PLUG_NAME, s);
    return true;
}

//==============================================================================
// Story 7-11: the window is the web app (spec 2026-12-01-desktop-single-window-webview-design.md).

void* OpenPreampApp::OpenWindow (void* pParent)
{
    parent_ = pParent;
    setupLifecycle();   // here, not in OnUIOpen: iPlug2 only calls that one for IGraphics editors (none here)
    // No grey flash before the page paints: the start page's colour behind it. Before the WebView exists
    // (Windows reads it at creation) and after (macOS reaches into the WKWebView it just created).
    nxdesk::platform::setWindowBackground (pParent, 0x0b, 0x06, 0x12);
    void* view = WebViewEditorDelegate::OpenWindow (pParent);
    nxdesk::platform::setWindowBackground (pParent, 0x0b, 0x06, 0x12);
    return view;
}

void OpenPreampApp::showWebPage()
{
    if (! engine_ || ! webReady_) return;
    if (audioBusy() && loadedUrl_.empty())
    {
        // Only before the web app is on screen: a device picked FROM the web app opens under it.
        // The web app waits for the audio device: loaded now, it would only say "No audio".
        const auto waited = std::chrono::steady_clock::now() - audioOpenStart_;
        std::string detail;
        if (waited > std::chrono::seconds (3))
           #ifdef __APPLE__
            detail = "Waiting for the audio device. If macOS asks whether OpenPreamp may record system audio, "
                     "answer that dialog (it may be behind this window).";
           #else
            detail = "Waiting for the audio device.";
           #endif
        const std::string html = nxdesk::web::statusPage ("Starting the audio engine…", detail, false);
        if (html != localPage_) { LoadHTML (html.c_str()); localPage_ = html; loadedUrl_.clear(); hostHello_ = false; }
        return;
    }
    const int  port    = bridge_.port();
    const bool gaveUp  = bridge_.gaveUp();
    if (port > 0 && ! gaveUp && bridge_.isHealthy())
    {
        const std::string url = "http://127.0.0.1:" + std::to_string (port) + "/";
        if (url != loadedUrl_)
        {
            log ("OpenPreamp: WebView loads " + url);
            LoadURL (url.c_str());
            loadedUrl_ = url;
            localPage_.clear();
            hostHello_ = false;   // a fresh page: it says hello when it listens
            lastHostState_.clear();
        }
        return;
    }
    // The web app is already up and the bridge is only restarting (network switch, a crash the
    // supervisor is recovering from): the SPA reconnects on its own, keep it on screen.
    if (! loadedUrl_.empty() && port > 0 && ! gaveUp) return;

    std::string title = "Starting the audio engine…", detail;
    bool retry = false;
    if (gaveUp)
    {
        title = "The web app stopped after repeated failures";
        detail = "Audio still runs. Log: " + nxdesk::pathToUtf8 (nxdesk::paths::logsDir());
        retry = true;
    }
    else if (port <= 0 && ! busy_)
    {
        title = bridgeBinaryFound_ ? "The web app could not start (no free port?)" : "The web app is missing (nexus-bridge not found)";
        detail = "Audio still runs. Log: " + nxdesk::pathToUtf8 (nxdesk::paths::logsDir());
        retry = bridgeBinaryFound_;
    }
    const std::string html = nxdesk::web::statusPage (title, detail, retry);
    if (html != localPage_)
    {
        LoadHTML (html.c_str());
        localPage_ = html;
        loadedUrl_.clear();
        hostHello_ = false;
    }
}

void OpenPreampApp::refreshStatus()
{
    if (! engine_) return;
    showWebPage();
    pushHostState (false);   // the status line lives in the web app's Desktop settings (spec D4/D5)
}

void OpenPreampApp::OnMessageFromWebView (const char* jsonStr)
{
    namespace hb = nxdesk::hostbridge;
    const auto json = nlohmann::json::parse (jsonStr ? jsonStr : "", nullptr, false);
    if (! hb::isOurs (json))
    {
        WebViewEditorDelegate::OnMessageFromWebView (jsonStr);   // iPlug2's own protocol
        return;
    }
    const hb::Request rq = hb::parse (json);
    if (rq.op == hb::Op::Retry)   // the local start page's button: harmless from any page
    {
        log ("OpenPreamp: Retry from the start page");
        post ([this] { restartBridgeAsync(); });
        return;
    }
    // Spec D5: only the web app this window loaded, on loopback, drives the host (D3 already locks
    // the navigation; this is the second door).
    if (! hb::isTrustedPage (loadedUrl_, bridge_.port()))
    {
        log ("OpenPreamp: WebView message '" + rq.name + "' refused: not from the local web app");
        return;
    }
    switch (rq.op)
    {
        case hb::Op::Hello:
            hostHello_ = true;
            pushHostState (true);
            break;
        case hb::Op::AudioList:
            sendHostDevices (rq.api);
            break;
        case hb::Op::AudioSet:
            if (audioBusy()) { log ("OpenPreamp: audio choice ignored, the device is still opening"); pushHostState (true); break; }
            log ("OpenPreamp: audio device chosen in the web app: " + (rq.audio.output.empty() ? std::string ("(default output)") : rq.audio.output));
            startAudioAsync (rq.audio, true);
            pushHostState (true);
            break;
        case hb::Op::NetworkSet:
            if (rq.flag == settings_.networkExposed) { pushHostState (true); break; }
            log (std::string ("OpenPreamp: network access ") + (rq.flag ? "opened" : "closed") + " from the web app");
            applyNetworkExposure (rq.flag);
            pushHostState (true);
            break;
        case hb::Op::SettingsSet:
            settings_.confirmQuit = rq.flag;
            nxdesk::saveSettings (settings_);
            pushHostState (true);
            break;
        case hb::Op::OpenExternal:
            if (! nxdesk::platform::openUrl (rq.url)) log ("OpenPreamp: could not open " + rq.url);
            break;
        case hb::Op::Quit:
            nxdesk::platform::requestClose (parentWindow());   // the close button's path, confirmation included
            break;
        case hb::Op::UpdateCheck:
            nxdesk::updater::checkNow();
            break;
        case hb::Op::Unknown:
            log ("OpenPreamp: unknown WebView message op '" + rq.name + "'");
            break;
        case hb::Op::Invalid:
            log ("OpenPreamp: WebView message '" + rq.name + "' refused: " + rq.error);
            break;
        case hb::Op::Retry:
            break;
    }
}

void OpenPreampApp::pushHostState (bool force)
{
    namespace hb = nxdesk::hostbridge;
    if (! hostHello_ || ! engine_) return;
    hb::State st;
    auto& a = st.audio;
    a.opening = audioBusy();
    a.choice  = settings_.audio;
    if (! a.opening)
    {
        a.running = audioError_.empty() && engine_->audioRunning();
        a.error   = audioError_;
        a.note    = audioNote_;
        if (engine_->systemCapturePermissionMissing())
            a.note += std::string (a.note.empty() ? "" : " ")
                    + "System audio is not captured: macOS has not allowed it. Allow OpenPreamp in System Settings"
                      " \u203a Privacy & Security \u203a Screen & System Audio Recording, then pick the device again.";
        if (a.running)
        {
            a.effective    = engine_->effectiveAudio();
            a.sampleRate   = (unsigned) engine_->sampleRate();
            a.bufferFrames = engine_->bufferFrames();
            a.inputs       = engine_->inputs();
            a.outputs      = engine_->outputs();
            a.xruns        = engine_->audioXruns();
        }
        else if (a.error.empty()) a.error = "Audio is not running. Pick an output device.";
    }
    st.networkExposed = settings_.networkExposed;
    st.networkBusy    = busy_ || bridgeBusy_;
    st.urls           = urls_;
    st.confirmQuit    = settings_.confirmQuit;
    st.appVersion     = PLUG_VERSION_STR;
    st.updater        = nxdesk::updater::available();
    st.about          = kCaveat;
    const std::string js = hb::dispatchScript (hb::stateJson (st));
    if (! force && js == lastHostState_) return;
    lastHostState_ = js;
    EvaluateJavaScript (js.c_str());
}

void OpenPreampApp::sendHostDevices (const std::string& api)
{
    namespace hb = nxdesk::hostbridge;
    if (audioBusy()) return;   // the open thread owns RtAudio; the SPA asks again once 'opening' clears
    const auto apis = engine_->audioApis();
    std::string key = api;
    if (key.empty()) key = engine_->effectiveAudio().api.empty() ? settings_.audio.api : engine_->effectiveAudio().api;
    if (key.empty() && ! apis.empty()) key = apis.front().key;
    const auto& devs = cachedDevices (key);
    EvaluateJavaScript (hb::dispatchScript (hb::devicesJson (key, apis, devs)).c_str());
}

bool OpenPreampApp::OnCanNavigateToURL (const char* url)
{
    // Only the web app and the local page load in the window; any other link goes to the browser.
    const std::string u = url ? url : "";
    const int port = bridge_.port();
    const std::string self = "http://127.0.0.1:" + std::to_string (port);
    if (u.empty() || u.rfind ("about:", 0) == 0 || u.rfind ("data:", 0) == 0) return true;
    if (port > 0 && (u == self || u.rfind (self + "/", 0) == 0)) return true;
    if (u.rfind ("http://", 0) == 0 || u.rfind ("https://", 0) == 0)
        if (! nxdesk::platform::openUrl (u)) log ("OpenPreamp: could not open " + u);
    return false;
}

//==============================================================================
// Story 7-11 D2: one window. Closing it (or Cmd+Q, File > Quit) quits the app after a
// confirmation; a logout / shutdown quits without asking; minimising is how it gets out of the way.

void OpenPreampApp::setupLifecycle()
{
    if (lifecycleReady_) return;
    lifecycleReady_ = true;
    nxdesk::hooks::setCloseHandler ([this] { return ! askQuit(); });
    nxdesk::hooks::setQuitHandler ([this]
    {
       #ifdef __APPLE__
        if (nxdesk::platform::systemEndingSession())
        {
            log ("OpenPreamp: the session is ending — quitting without asking");
            quitConfirmed_ = true;
        }
       #endif
        return ! askQuit();
    });
    nxdesk::hooks::setEndSessionHandler ([this]
    {
        // Windows kills the process as soon as WM_ENDSESSION returns: the destructor never runs.
        log ("OpenPreamp: the session is ending — stopping the engine and the bridge");
        saveWindowFrame();
        shutdownNow();
    });
   #ifdef __APPLE__
    nxdesk::platform::onDockReopen ([this] { nxdesk::platform::restoreWindow (parentWindow()); });
    // Sparkle calls this on the main thread right before it terminates the app itself.
    nxdesk::updater::start ([this] { log ("OpenPreamp: quitting to install an update"); quitConfirmed_ = true; });
   #else
    // WinSparkle calls this on its own thread once the installer is running: quit, without asking.
    nxdesk::updater::start ([this]
    {
        post ([this]
        {
            log ("OpenPreamp: quitting to install an update");
            quitConfirmed_ = true;
            nxdesk::platform::requestClose (parentWindow());
        });
    });
   #endif
}

bool OpenPreampApp::askQuit()
{
    if (quitConfirmed_) return true;   // asked once already (the window close then quits the app)
    if (askingQuit_) return false;     // the question is on screen: this second request is the same one
    if (settings_.confirmQuit)
    {
        askingQuit_ = true;
        bool dontAsk = false;
        const bool quit = nxdesk::platform::confirmQuit (parentWindow(), dontAsk);
        askingQuit_ = false;
        if (! quit) { log ("OpenPreamp: quit cancelled"); return false; }
        if (dontAsk)
        {
            settings_.confirmQuit = false;
            nxdesk::saveSettings (settings_);
            log ("OpenPreamp: quit confirmation switched off (\"Don't ask again\")");
        }
    }
    quitConfirmed_ = true;
    log ("OpenPreamp: quitting");
    saveWindowFrame();
    return true;
}

void OpenPreampApp::saveWindowFrame()
{
    nxdesk::platform::Frame f;
    if (! nxdesk::platform::getWindowFrame (parentWindow(), f)) return;
    settings_.window = nxdesk::WindowFrame { true, f.x, f.y, f.w, f.h, f.maximized };
    nxdesk::saveSettings (settings_);
}

void OpenPreampApp::startAudioAsync (const nxdesk::AudioChoice& choice, bool persist)
{
    // The CHOICE is copied: the UI thread owns settings_. Everything the result touches is posted
    // back to the UI thread; until then audioBusy() keeps OnIdle and the status away from the device.
    // Never called while a previous open runs (audioBusy() refuses it), so the join is immediate.
    if (audioThread_.joinable()) audioThread_.join();
    audioError_.clear(); audioNote_.clear();
    audioOpening_.store (true);
    audioOpenStart_ = std::chrono::steady_clock::now();
    audioThread_ = std::thread ([this, choice, persist]
    {
        const auto r = engine_->openAudio (choice);
        post ([this, r, choice, persist]
        {
            audioOpening_.store (false);
            if (r.ok) audioNote_ = r.message;
            else      audioError_ = r.message;
            if (! r.message.empty()) log ("Audio: " + r.message);
            if (persist)
            {
                settings_.audio = choice;   // the CHOICE is what is persisted, never the resolved device
                nxdesk::saveSettings (settings_);
            }
            devCacheValid_ = false;   // re-enumerated at the next list (the user is at the selectors)
            const auto s = std::chrono::duration_cast<std::chrono::seconds> (std::chrono::steady_clock::now() - audioOpenStart_).count();
            if (s >= 5) log ("OpenPreamp: the audio device took " + std::to_string ((long long) s) + " s to open");
            refreshStatus();
        });
    });
}

const std::vector<nxdesk::AudioDevice>& OpenPreampApp::cachedDevices (const std::string& apiKey)
{
    // A fresh RtAudio probe costs up to hundreds of ms on CoreAudio / WASAPI; layout() used to run
    // one at every status change (review 2026-10-28). Re-enumerated when the API changes, after an
    // open (the user is at the selectors) and after an audio error (something was unplugged).
    if (! devCacheValid_ || devCacheApi_ != apiKey)
    {
        devCache_ = engine_->audioDevices (apiKey);
        devCacheApi_ = apiKey;
        devCacheValid_ = true;
    }
    return devCache_;
}

//==============================================================================
// Bridge + resource resolution (story 7.4 / 7.7 bundle contract)

fs::path OpenPreampApp::bundledResourceDir() const
{
    // macOS: <App>.app/Contents/MacOS/<exe> → Contents/Resources (story 7-10 D10). Elsewhere: beside the exe.
    const fs::path exe = nxdesk::platform::executablePath();
   #ifdef __APPLE__
    return exe.parent_path().parent_path() / "Resources";
   #else
    return exe.parent_path();
   #endif
}

fs::path OpenPreampApp::appContainerDir() const
{
    // The folder containing the .app (macOS) or the exe — in a dev build a few parents below the repo.
    const fs::path exe = nxdesk::platform::executablePath();
   #ifdef __APPLE__
    return exe.parent_path().parent_path().parent_path().parent_path();
   #else
    return exe.parent_path();
   #endif
}

fs::path OpenPreampApp::resolveBridgeBinary() const
{
   #ifdef _WIN32
    const char* exeName = "nexus-bridge.exe";
   #else
    const char* exeName = "nexus-bridge";
   #endif
    std::error_code ec;
    const fs::path bundled = bundledResourceDir() / exeName;            // 1) the shipped layout
    if (fs::is_regular_file (bundled, ec)) return bundled;
    fs::path d = appContainerDir();                                      // 2) the dev tree, ≤ 8 parents up
    for (int i = 0; i < 8 && ! d.empty(); ++i)
    {
        const fs::path cand = d / "webapp" / "backend" / "target" / "release" / exeName;
        if (fs::is_regular_file (cand, ec)) return cand;
        if (d == d.parent_path()) break;
        d = d.parent_path();
    }
    return {};   // the start page says so (audio still runs). Never PATH.
}

fs::path OpenPreampApp::resolveStaticDir() const
{
    std::error_code ec;
    const fs::path bundled = bundledResourceDir() / "dist";
    if (fs::is_directory (bundled, ec)) return bundled;
    fs::path d = appContainerDir();
    for (int i = 0; i < 8 && ! d.empty(); ++i)
    {
        const fs::path cand = d / "webapp" / "frontend" / "dist";
        if (fs::is_directory (cand, ec)) return cand;
        if (d == d.parent_path()) break;
        d = d.parent_path();
    }
    return {};
}

std::string OpenPreampApp::currentBindHost() const
{
    return settings_.networkExposed ? "0.0.0.0" : "127.0.0.1";   // fail closed
}

void OpenPreampApp::startBridge (const std::string& bindHost)
{
    BridgeSupervisor::Config cfg;
    cfg.bridgeBinary   = resolveBridgeBinary();
    cfg.staticDir      = resolveStaticDir();
    cfg.sampleTowerDir = nxdesk::paths::sampleTowerDir();
    cfg.preferredPort  = 8088;   // NOT 8080 (the vite dev server)
    cfg.bindHost       = bindHost.empty() ? std::string ("127.0.0.1") : bindHost;
    cfg.configDir      = nxdesk::paths::configDir();   // D4: <root>/config, created by the bridge
    cfg.pidFile        = nxdesk::paths::pidFile();     // D3
    cfg.systemLoopbackSupported = engine_->systemLoopbackSupported();
    bridgeBinaryFound_ = ! cfg.bridgeBinary.empty();
    if (! bridgeBinaryFound_)
        log ("OpenPreamp: nexus-bridge binary not found — the web UI will be unavailable (audio still runs). Build webapp/backend first.");
    bridge_.start (std::move (cfg));
}

void OpenPreampApp::restartBridgeAsync()
{
    // Off the UI thread: stop() joins a thread that may sit in an 800 ms probe. Audio is untouched:
    // the engine + ControlServer live here, the bridge is downstream. Restarting logs everyone out.
    // Asked again while one runs (the toggle flipped back before the rebuild disabled it): remembered
    // and run once more afterwards, so the bridge always ends on the bind host settings.json names —
    // dropping it left the box exposed while the toggle said closed (review 2026-10-28).
    if (bridgeBusy_) { restartPending_ = true; return; }
    bridgeBusy_ = true;
    setBusy (true);
    const std::string host = currentBindHost();
    if (restartThread_.joinable()) restartThread_.join();
    restartThread_ = std::thread ([this, host]
    {
        bridge_.stop();
        startBridge (host);
        post ([this]
        {
            bridgeBusy_ = false;
            if (restartPending_)
            {
                restartPending_ = false;
                restartBridgeAsync();   // reads currentBindHost() afresh
                return;
            }
            urls_ = bridge_.reachableUrls();
            setBusy (false);
        });
    });
}

//==============================================================================
// Story 7.5 — network exposure, switched from the web app (Settings › Access, network.set). The
// password is the web app's own business (SecurityPanel): set from this window, it reaches the bridge
// on loopback, which the bridge treats as physical presence.

void OpenPreampApp::applyNetworkExposure (bool open)
{
    settings_.networkExposed = open;
    nxdesk::saveSettings (settings_);
    restartBridgeAsync();
}
