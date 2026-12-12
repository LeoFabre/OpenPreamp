// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#pragma once
// desktop/src/Updater.h — the desktop app's self-update (Sparkle 2 on macOS, WinSparkle on Windows).
// Built only with -DOPENPREAMP_UPDATER=ON (CI release builds); otherwise Updater_stub.cpp: available() false.
//
// The feed is one appcast per OS attached to every GitHub release; "releases/latest/download/..." always
// serves the newest PUBLISHED one, so publishing a draft is what ships an update. Each archive is signed
// with the project's Ed25519 key (desktop/scripts/appcast.py); the public half is compiled in, and an
// update whose signature does not match is refused by Sparkle / WinSparkle themselves.
//
// The first automatic check asks the user first (both libraries' default): nothing calls home unasked.

#include <functional>

namespace nxdesk::updater {

/** Starts the updater. UI thread, once the window exists. `quitForUpdate` runs on the UI thread when the
 *  updater needs the app gone to install: it must quit WITHOUT the quit confirmation. */
void start (std::function<void()> quitForUpdate);
bool available();   // compiled in and started
void checkNow();    // "Check for updates": shows the library's own window (UI thread)
void stop();        // before the app exits

} // namespace nxdesk::updater
