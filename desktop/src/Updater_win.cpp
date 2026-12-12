// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// desktop/src/Updater_win.cpp — WinSparkle. It downloads the new setup.exe, checks its Ed25519 signature,
// runs it with the appcast's installer arguments, then asks the app to quit (shutdown request callback,
// called on WinSparkle's own thread).
#include "Updater.h"
#include "Platform.h"

#include <winsparkle.h>

#ifndef OPENPREAMP_UPDATE_FEED
  #error "OPENPREAMP_UPDATE_FEED missing (set by CMake with OPENPREAMP_UPDATER=ON)"
#endif
#ifndef OPENPREAMP_UPDATE_PUBKEY
  #error "OPENPREAMP_UPDATE_PUBKEY missing (set by CMake with OPENPREAMP_UPDATER=ON)"
#endif
#ifndef OPENPREAMP_VERSION
  #error "OPENPREAMP_VERSION missing (set by CMake with OPENPREAMP_UPDATER=ON)"
#endif

namespace nxdesk::updater {

static bool gStarted = false;
static std::function<void()> gQuit;

void start (std::function<void()> quitForUpdate)
{
    if (gStarted) return;
    gQuit = std::move (quitForUpdate);
    win_sparkle_set_appcast_url (OPENPREAMP_UPDATE_FEED);
    win_sparkle_set_eddsa_public_key (OPENPREAMP_UPDATE_PUBKEY);
    win_sparkle_set_app_details (L"OpenPreamp", L"OpenPreamp",
                                 nxdesk::platform::toWide (OPENPREAMP_VERSION).c_str());
    win_sparkle_set_shutdown_request_callback ([] { if (gQuit) gQuit(); });   // gQuit marshals to the UI thread
    win_sparkle_init();
    gStarted = true;
}

bool available() { return gStarted; }

void checkNow() { if (gStarted) win_sparkle_check_update_with_ui(); }

void stop() { if (gStarted) { win_sparkle_cleanup(); gStarted = false; } }

} // namespace nxdesk::updater
