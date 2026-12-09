// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#pragma once
// desktop/src/OpenPreampApp.h — the OpenPreamp desktop host on iPlug2 (story 7-10).
//
// The iPlug2 "plug-in" is the WINDOW and the owner of everything: the engine side (EngineHost:
// InputCore + ControlServer + patchbay + capture + the RtAudio device), the bridge child
// (BridgeSupervisor), the settings and story 7.5's network exposure. It is to the desktop what
// render.cpp is to the Bela. The window is a WebView showing the web app itself (story 7-11); the
// app's own settings reach it through HostBridgeProtocol.h.
//
// iPlug2's own APP host is neutralised (patch 0007, SetNoIO): ProcessBlock is never called, the
// window and the idle timer are all we take from it.
//
// Threading: everything in this class runs on the UI thread except the worker threads
// (restartThread_, audioThread_), which hand results back through post() → OnIdle(). They are joined
// FIRST in the destructor, which is what makes their raw `this` capture sound.

#include "IPlug_include_in_plug_hdr.h"

#include "AudioEngineHost.h"   // AudioDevice (the device cache); no RtAudio include
#include "BridgeSupervisor.h"
#include "Settings.h"

#include <atomic>
#include <chrono>
#include <deque>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace nxdesk { class EngineHost; }

class OpenPreampApp final : public iplug::Plugin
{
public:
    explicit OpenPreampApp (const iplug::InstanceInfo& info);
    ~OpenPreampApp() override;

    void ProcessBlock (iplug::sample** inputs, iplug::sample** outputs, int nFrames) override;
    void OnIdle() override;
    bool OnHostRequestingAboutBox() override;
    // Story 7-11: the window is a WebView showing the web app (WebViewEditorDelegate).
    void* OpenWindow (void* pParent) override;
    void OnMessageFromWebView (const char* json) override;
    bool OnCanNavigateToURL (const char* url) override;
    void OnWebContentLoaded() override {}          // iPlug2's would push its parameter list into the SPA

private:
    // ---- UI ----
    void showWebPage();                            // the start / error page, or the web app once the bridge is up
    std::string loadedUrl_;                        // what the WebView shows ("" = the local page)
    std::string localPage_;                        // the local page last shown (so it is not reloaded every tick)
    void*       parent_ = nullptr;                 // the native view the WebView sits in
    bool        webReady_ = false;                 // the WebView exists (WebView2 creates it asynchronously)
    void rebuildUi();                              // deferred: never from inside a control callback
    void post (std::function<void()> fn);          // marshal to the UI thread (drained in OnIdle)
    void setBusy (bool busy);
    void* parentWindow() const;
    void refreshStatus();                          // the start page + the web app's audio line

    // ---- story 7-11 D2: close = quit, with confirmation; hide = minimise (iPlug2 patch 0008) ----
    void setupLifecycle();
    bool askQuit();                                // true = go ahead and quit (asked at most once)
    bool quitConfirmed_ = false;
    bool askingQuit_    = false;                   // the confirmation is on screen: a second request waits
    bool lifecycleReady_ = false;

    // ---- story 7-11: the audio device opens AFTER the window, on its own thread ----
    // macOS can hold that open for as long as its "record system audio" permission dialog is
    // unanswered (Core Audio retries every 30 s); the window must be up meanwhile, saying why.
    void startAudioAsync (const nxdesk::AudioChoice& choice, bool persist);   // persist: a choice from the web app
    std::thread                           audioThread_;
    std::atomic<bool>                     audioOpening_ { false };
    std::chrono::steady_clock::time_point audioOpenStart_ {};

    // ---- story 7-11 D5: the web app <-> host channel (HostBridgeProtocol.h) ----
    void pushHostState (bool force);               // the 'state' event, only when it changed (unless forced)
    void sendHostDevices (const std::string& api);
    bool        hostHello_ = false;                // the loaded web app said hello: it listens
    std::string lastHostState_;                    // the last state sent (so a tick sends nothing new)

    // ---- story 7-11: the window's frame, remembered across launches (settings.json) ----
    void saveWindowFrame();
    bool frameRestored_ = false;
    bool audioBusy() const                         // the device is being opened: leave the engine's audio alone
    {
        return audioOpening_.load();
    }
    void shutdownNow();                            // workers, bridge, engine; idempotent (destructor + logoff)
    bool shutDown_ = false;

    // ---- audio ----
    const std::vector<nxdesk::AudioDevice>& cachedDevices (const std::string& apiKey);   // enumerated once per API, not per layout

    // ---- bridge ----
    void startBridge (const std::string& bindHost);
    void restartBridgeAsync();
    std::string currentBindHost() const;
    std::filesystem::path bundledResourceDir() const;
    std::filesystem::path appContainerDir() const;
    std::filesystem::path resolveBridgeBinary() const;
    std::filesystem::path resolveStaticDir() const;

    // ---- story 7.5: network exposure (the password lives in the web app) ----
    void applyNetworkExposure (bool open);

    nxdesk::Settings                   settings_;
    std::unique_ptr<nxdesk::EngineHost> engine_;
    BridgeSupervisor                   bridge_;

    std::mutex                          queueMx_;
    std::deque<std::function<void()>>   queue_;
    bool                                draining_ = false;
    std::thread                         restartThread_;
    std::atomic<bool>                   quitting_ { false };    // set first in the destructor: the workers stop waiting
    bool                                busy_ = false;          // a bridge restart is in flight
    bool                                bridgeBusy_ = false;    // restart re-entry guard
    bool                                restartPending_ = false; // a restart was asked while one ran: run it again after
    bool                                bridgeBinaryFound_ = false;

    std::vector<std::string>            urls_;
    std::string                         audioError_;
    std::string                         audioNote_;
    std::vector<nxdesk::AudioDevice>    devCache_;
    std::string                         devCacheApi_;
    bool                                devCacheValid_ = false;
    int                                 idleTicks_ = 0;
};
