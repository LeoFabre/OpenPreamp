// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#pragma once
// desktop/src/EngineHost.h — the ENGINE side of the desktop host (story 7-10): the InputCore, its
// in-process ControlServer (:51099), the runtime patchbay + routing declaration (7.3/7.6), the
// system-audio capture (7.8) and the RtAudio device (AudioEngineHost). It is what render.cpp is to
// the Bela, minus the window.
//
// Deliberately a pimpl with NO engine include in this header: on Windows, InputCore.h → MeterShm.hpp
// and ControlServer.h define NOGDI/NOMINMAX before <windows.h>, while IGraphics needs GDI. The two
// worlds must never meet in one translation unit — OpenPreampApp.cpp sees only this header.

#include "Settings.h"   // AudioChoice

#include <memory>
#include <string>
#include <vector>

namespace nxdesk {

struct AudioApi;
struct AudioDevice;

class EngineHost
{
public:
    EngineHost();
    ~EngineHost();
    EngineHost (const EngineHost&) = delete;
    EngineHost& operator= (const EngineHost&) = delete;

    // ControlServer on 127.0.0.1:51099 — start it BEFORE spawning the bridge (its control client).
    bool startControlServer();

    // Audio device. open() runs the desktop prepareToPlay sequence (engine rate + defaults, channel
    // map, routing declaration, capture) before the stream starts. Returns ok + a message.
    struct OpenResult { bool ok = false; std::string message; };
    OpenResult openAudio (const AudioChoice& choice);
    void       closeAudio();
    bool       audioRunning() const;          // opened and not closed by us
    bool       audioStreamAlive() const;      // ... and the backend still runs it (unplug → false)
    double     sampleRate()   const;
    unsigned   bufferFrames() const;          // what the device actually gave (may differ from the choice)
    int        inputs()       const;
    int        outputs()      const;
    const AudioChoice& effectiveAudio() const;
    // Review 2026-10-28: the stream thread reports through flags, the UI thread polls them.
    bool       pollAudioError (std::string& text);   // true once per backend error (device disconnect…)
    unsigned   audioXruns() const;                   // underruns/overflows since the stream opened
    std::vector<AudioApi>    audioApis() const;
    std::vector<AudioDevice> audioDevices (const std::string& apiKey) const;

    bool systemLoopbackSupported() const;
    bool systemCapturePermissionMissing() const;   // macOS: routed to system audio, permission not granted

    // The SPA may route a port to "system" while the stream runs; the persist hook (ControlServer
    // thread) flags it and the UI thread calls this from its idle tick to start/stop the capture.
    // Returns true when something changed. (Story 7-10 Task 2: fixed rather than kept at parity.)
    bool pollCaptureChange();

    // Destructor order: the caller stops the bridge FIRST, then this: routing provider cleared →
    // ControlServer stopped (unblocks accept, joins) → audio closed.
    void shutdown();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace nxdesk
