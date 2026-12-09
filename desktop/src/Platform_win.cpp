// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// desktop/src/Platform_win.cpp — see Platform.h.
#include "Platform.h"

#ifndef WIN32_LEAN_AND_MEAN
 #define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
 #define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>
#include <cwchar>      // swprintf
#include <objbase.h>    // COM (`interface`, CoTaskMemFree): WIN32_LEAN_AND_MEAN drops it from <windows.h>, WebView2.h needs it
#include <WebView2.h>   // GetAvailableCoreWebView2BrowserVersionString (SDK + static loader via iPlug2's WebView.cmake)

namespace nxdesk::platform {

std::wstring toWide (const std::string& s)
{
    if (s.empty()) return {};
    const int n = MultiByteToWideChar (CP_UTF8, 0, s.c_str(), (int) s.size(), nullptr, 0);
    std::wstring w ((size_t) n, L'\0');
    MultiByteToWideChar (CP_UTF8, 0, s.c_str(), (int) s.size(), w.data(), n);
    return w;
}

std::string fromWide (const std::wstring& w)
{
    if (w.empty()) return {};
    const int n = WideCharToMultiByte (CP_UTF8, 0, w.c_str(), (int) w.size(), nullptr, 0, nullptr, nullptr);
    std::string s ((size_t) n, '\0');
    WideCharToMultiByte (CP_UTF8, 0, w.c_str(), (int) w.size(), s.data(), n, nullptr, nullptr);
    return s;
}

bool openUrl (const std::string& url)
{
    // No connectivity check: a loopback URL must open offline.
    const auto r = (INT_PTR) ShellExecuteW (nullptr, L"open", toWide (url).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    return r > 32;
}

bool ensureWebViewRuntime()
{
    // Microsoft's own presence test (WebView2 distribution docs): a version string, or none.
    LPWSTR version = nullptr;
    const HRESULT hr = GetAvailableCoreWebView2BrowserVersionString (nullptr, &version);
    if (SUCCEEDED (hr) && version != nullptr)
    {
        CoTaskMemFree (version);
        return true;
    }
    const int answer = MessageBoxW (nullptr,
        L"OpenPreamp needs the Microsoft Edge WebView2 Runtime, which is not installed on this PC.\n\n"
        L"It comes with Windows 11 and up-to-date Windows 10. Open Microsoft's download page now?",
        L"OpenPreamp", MB_YESNO | MB_ICONERROR);
    if (answer == IDYES) openUrl ("https://developer.microsoft.com/microsoft-edge/webview2/consumer/");
    return false;
}

void alert (void* parentWindow, const std::string& title, const std::string& text)
{
    MessageBoxW ((HWND) parentWindow, toWide (text).c_str(), toWide (title).c_str(), MB_OK | MB_ICONINFORMATION);
}

std::filesystem::path executablePath()
{
    wchar_t buf[MAX_PATH * 2];
    const DWORD n = GetModuleFileNameW (nullptr, buf, (DWORD) (sizeof buf / sizeof buf[0]));
    return n > 0 ? std::filesystem::path (std::wstring (buf, n)) : std::filesystem::path();
}

void setWindowBackground (void*, unsigned char r, unsigned char g, unsigned char b)
{
    // WebView2 reads it when its controller is created (ICoreWebView2Controller2::DefaultBackgroundColor,
    // "WEBVIEW2_DEFAULT_BACKGROUND_COLOR", hex AARRGGBB). The dialog behind keeps the system colour
    // until the WebView exists. Inherited by the bridge child, which ignores it.
    wchar_t v[16];
    swprintf (v, 16, L"FF%02X%02X%02X", r, g, b);
    SetEnvironmentVariableW (L"WEBVIEW2_DEFAULT_BACKGROUND_COLOR", v);
}

void requestClose (void* view)
{
    HWND w = view ? GetAncestor ((HWND) view, GA_ROOT) : nullptr;
    if (w != nullptr) PostMessageW (w, WM_CLOSE, 0, 0);   // posted: the close may ask a question
}

} // namespace nxdesk::platform

//==============================================================================
// Story 7-11: the WebView window's lifecycle.

#include <commctrl.h>

// TaskDialogIndirect (the "Don't ask again" box) lives in Common Controls v6 only: ask for it in the
// manifest, and look it up at run time so a missing v6 degrades to a plain message box.
#pragma comment(linker, "\"/manifestdependency:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

namespace nxdesk::platform {

bool confirmQuit (void* parentWindow, bool& dontAskAgain)
{
    dontAskAgain = false;
    HWND owner = parentWindow ? GetAncestor ((HWND) parentWindow, GA_ROOT) : nullptr;
    using TDI = HRESULT (WINAPI*) (const TASKDIALOGCONFIG*, int*, int*, BOOL*);
    HMODULE cc = GetModuleHandleW (L"comctl32.dll");
    auto tdi = cc ? reinterpret_cast<TDI> (reinterpret_cast<void*> (GetProcAddress (cc, "TaskDialogIndirect"))) : nullptr;
    if (tdi != nullptr)
    {
        const TASKDIALOG_BUTTON buttons[] = { { IDOK, L"Quit" }, { IDCANCEL, L"Cancel" } };
        TASKDIALOGCONFIG c {};
        c.cbSize = sizeof c;
        c.hwndParent = owner;
        c.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION | TDF_POSITION_RELATIVE_TO_WINDOW;
        c.pszWindowTitle = L"OpenPreamp";
        c.pszMainInstruction = L"Quit OpenPreamp?";
        c.pszContent = L"The sound stops, and the web app closes on every device connected to it.";
        c.pButtons = buttons;
        c.cButtons = 2;
        c.nDefaultButton = IDOK;
        c.pszVerificationText = L"Don't ask again";
        int button = IDCANCEL;
        BOOL ticked = FALSE;
        if (SUCCEEDED (tdi (&c, &button, nullptr, &ticked)))
        {
            const bool quit = button == IDOK;
            dontAskAgain = quit && ticked;
            return quit;
        }
    }
    return MessageBoxW (owner, L"The sound stops, and the web app closes on every device connected to it.",
                        L"Quit OpenPreamp?", MB_OKCANCEL | MB_ICONQUESTION | MB_DEFBUTTON1) == IDOK;
}

bool getWindowFrame (void* view, Frame& out)
{
    HWND w = view ? GetAncestor ((HWND) view, GA_ROOT) : nullptr;
    WINDOWPLACEMENT wp { sizeof wp };
    if (w == nullptr || ! GetWindowPlacement (w, &wp)) return false;
    const RECT& r = wp.rcNormalPosition;   // the restored rect, even while minimised / maximised
    out = Frame { (int) r.left, (int) r.top, (int) (r.right - r.left), (int) (r.bottom - r.top), wp.showCmd == SW_SHOWMAXIMIZED };
    return out.w > 0 && out.h > 0;
}

bool setWindowFrame (void* view, const Frame& f)
{
    HWND w = view ? GetAncestor ((HWND) view, GA_ROOT) : nullptr;
    if (w == nullptr || f.w < 360 || f.h < 300) return false;
    const RECT r { f.x, f.y, f.x + f.w, f.y + f.h };
    if (MonitorFromRect (&r, MONITOR_DEFAULTTONULL) == nullptr) return false;   // that screen is gone
    WINDOWPLACEMENT wp { sizeof wp };
    if (! GetWindowPlacement (w, &wp)) return false;
    wp.rcNormalPosition = r;
    wp.showCmd = f.maximized ? SW_SHOWMAXIMIZED : SW_SHOWNORMAL;
    wp.flags = 0;
    return SetWindowPlacement (w, &wp) != FALSE;
}

void restoreWindow (void* view)
{
    HWND w = view ? GetAncestor ((HWND) view, GA_ROOT) : nullptr;
    if (w == nullptr) return;
    ShowWindow (w, IsIconic (w) ? SW_RESTORE : SW_SHOW);
    SetForegroundWindow (w);
}

} // namespace nxdesk::platform
