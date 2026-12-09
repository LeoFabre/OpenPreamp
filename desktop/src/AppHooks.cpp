// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// desktop/src/AppHooks.cpp — see AppHooks.h: the extern "C" side of iPlug2 patch 0008.
#include "AppHooks.h"
#include "Platform.h"

namespace nxdesk::hooks {
namespace {
std::function<bool()> gClose;        // UI thread only
std::function<bool()> gQuit;
std::function<void()> gEndSession;
}

void setCloseHandler      (std::function<bool()> handler) { gClose = std::move (handler); }
void setQuitHandler       (std::function<bool()> handler) { gQuit = std::move (handler); }
void setEndSessionHandler (std::function<void()> handler) { gEndSession = std::move (handler); }

} // namespace nxdesk::hooks

using namespace nxdesk::hooks;

extern "C" bool OpenPreamp_OnMainWindowClose (void) { return gClose ? gClose() : false; }
extern "C" bool OpenPreamp_OnQuitRequest (void)     { return gQuit ? gQuit() : false; }
extern "C" void OpenPreamp_OnEndSession (void)      { if (gEndSession) gEndSession(); }

#ifdef __APPLE__
// applicationShouldTerminate: > 0 holds the quit (NSTerminateLater), and AppKit then waits for
// replyToApplicationShouldTerminate, which cancelTermination() sends.
extern "C" int OpenPreamp_OnAppShouldTerminate (void)
{
    if (! gQuit || ! gQuit()) return 0;
    nxdesk::platform::cancelTermination();
    return 1;
}
#endif
