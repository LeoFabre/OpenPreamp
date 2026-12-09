// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#pragma once
// desktop/src/Platform.h — the few OS calls the app needs outside iPlug2: open a URL
// (NOT IGraphics::OpenURL — on Windows it checks InternetGetConnectedState() first and does nothing
// for a 127.0.0.1 URL on an offline PC, IGraphicsWin.cpp:1691; kept for the record), a modal message box, and the
// executable's location for the bundle-resource resolver.

#include <filesystem>
#include <functional>
#include <string>

namespace nxdesk::platform {

bool openUrl (const std::string& url);                                           // direct ShellExecuteW / NSWorkspace
void alert (void* parentWindow, const std::string& title, const std::string& text);   // modal, UI thread only
std::filesystem::path executablePath();                                          // the running binary

// Story 7-11: the WebView window's lifecycle (close = quit, with confirmation; hide = minimise).
// The quit confirmation: true = quit. `dontAskAgain` is set when the user ticked the box (Windows
// without TaskDialog falls back to a plain OK/Cancel box with no box to tick).
bool confirmQuit (void* parentWindow, bool& dontAskAgain);
void restoreWindow (void* viewInWindow);           // de-minimise + bring to the front
// The colour shown before the page paints (no grey flash): the window's background, and the WebView's
// own (macOS: it stops drawing one, so the window's shows through; Windows: WebView2's default
// background, set through its environment variable, so call it before the WebView is created).
void setWindowBackground (void* viewInWindow, unsigned char r, unsigned char g, unsigned char b);
void requestClose (void* viewInWindow);            // as if the close button was clicked, after this call returns
// The window's frame, to remember it across launches. get: false when there is no window. set: does
// nothing (returns false) when the frame would not land on a connected screen, or is too small.
struct Frame { int x = 0, y = 0, w = 0, h = 0; bool maximized = false; };
bool getWindowFrame (void* viewInWindow, Frame& out);
bool setWindowFrame (void* viewInWindow, const Frame& f);
#ifdef __APPLE__
bool systemEndingSession();                        // the quit comes from a logout / restart / shutdown
void cancelTermination();                          // answers a held applicationShouldTerminate with NO
void onDockReopen (std::function<void()> fn);      // a click on the Dock icon (the window may be minimised)
#endif

#ifdef _WIN32
// Story 7-11 D6: the WebView2 runtime (Evergreen; the installer runs Microsoft's bootstrapper when it is
// missing). Absent: a box says so and offers the download page, then false: the app must not run
// without its window.
bool ensureWebViewRuntime();
std::wstring toWide (const std::string& utf8);
std::string  fromWide (const std::wstring& w);
#endif

} // namespace nxdesk::platform
