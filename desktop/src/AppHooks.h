// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#pragma once
// desktop/src/AppHooks.h — what closing and quitting do, decided by OpenPreampApp. iPlug2 patch 0008
// calls the extern "C" hooks defined in AppHooks.cpp, which forward to the handlers set here.
//
//   close     WM_CLOSE: the close button, Alt+F4, Cmd+W
//   quit      File > Quit (Windows ID_QUIT); Cmd+Q / the app menu's Quit / a logout (macOS)
//   endSession Windows logoff / shutdown (WM_ENDSESSION): no question, stop everything now
//
// close and quit return TRUE when the window must STAY: the user cancelled the quit confirmation
// (story 7-11). No handler = stock iPlug2
// (the window closes, the app quits). UI thread only. Platform-free header.

#include <functional>

namespace nxdesk::hooks {

void setCloseHandler      (std::function<bool()> handler);
void setQuitHandler       (std::function<bool()> handler);
void setEndSessionHandler (std::function<void()> handler);

} // namespace nxdesk::hooks
