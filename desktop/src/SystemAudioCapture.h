// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#pragma once
// desktop/src/SystemAudioCapture.h — story 7.8's OS-audio capture, ported off the 7.1 framework (story 7-10 AC 7).
//
// Captures what the computer is playing and feeds it, at the ENGINE rate, into the Patchbay's
// system-audio ring — so a port routed to SrcKind::SystemLoopback (typically Input A) hears the
// system audio with no third-party virtual cable and no signed driver.
//
// The capture runs on its OWN OS thread / IOProc and pushes into the lock-free SPSC ring via
// Patchbay::pushSystemAudio(); the audio thread drains it in gather(). This class never touches the
// audio thread and the audio thread never blocks on it.
//
// Backends (compile-time, desktop/CMakeLists.txt):
//   * Windows — WASAPI process loopback, own process tree excluded (10 2004+).  [SystemAudioCapture_win.cpp]
//   * macOS   — Core Audio process tap, own process excluded, others muted (14.2+). [SystemAudioCapture_mac.mm]
//   * other   — stub: platformSupported()==false, start() returns false.           [SystemAudioCapture_stub.cpp]
//
// INCLUDE ORDER MATTERS on Windows: this header pulls host/Patchbay.h → InputCore.h → MeterShm.hpp,
// which defines NOGDI/NOBITMAP before <windows.h>; _win.cpp relies on including it before <mmreg.h>.

#include "host/Patchbay.h"

#include <memory>
#include <string>

class SystemAudioCapture
{
public:
    explicit SystemAudioCapture (nxhost::Patchbay& pb);
    ~SystemAudioCapture();
    SystemAudioCapture (const SystemAudioCapture&) = delete;
    SystemAudioCapture& operator= (const SystemAudioCapture&) = delete;

    static bool platformSupported();

    /// Human name of the endpoint this backend would capture, or empty when the backend cannot
    /// self-capture. Both shipped backends exclude our own process at the source and return empty;
    /// the host-side feedback guard stays for any future endpoint-mix backend.
    static std::string captureTargetName();

    /// Begin capturing, resampling to `engineRate`, pushing into the Patchbay ring. Idempotent: if
    /// already running it is stopped and restarted. Returns false if unsupported or the endpoint
    /// could not be opened — the feature then simply stays off (the port reads silence).
    bool start (double engineRate);
    void stop();
    bool running() const;
    double rate() const;   // the engine rate it was started with (0 when stopped)
    /// macOS: true after the last start() found the system-audio permission not granted (denied, or a
    /// prompt nobody answered). The capture is then NOT left open: a tap waiting on its permission makes
    /// macOS ask again and again (seen at every wake, 2026-12-03). Always false elsewhere.
    bool permissionMissing() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    nxhost::Patchbay& pb_;
};
