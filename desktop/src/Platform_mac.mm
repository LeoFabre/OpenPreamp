// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// desktop/src/Platform_mac.mm — see Platform.h. Compiled with ARC.
#include "Platform.h"

#import <Cocoa/Cocoa.h>
#include <mach-o/dyld.h>
#include <cmath>
#include <vector>

namespace nxdesk::platform {

bool openUrl (const std::string& url)
{
    @autoreleasepool
    {
        NSURL* u = [NSURL URLWithString: [NSString stringWithUTF8String: url.c_str()]];
        return u != nil && [[NSWorkspace sharedWorkspace] openURL: u];
    }
}

void alert (void*, const std::string& title, const std::string& text)
{
    @autoreleasepool
    {
        NSAlert* a = [[NSAlert alloc] init];
        a.messageText = [NSString stringWithUTF8String: title.c_str()];
        a.informativeText = [NSString stringWithUTF8String: text.c_str()];
        [a addButtonWithTitle: @"OK"];
        [a runModal];
    }
}

std::filesystem::path executablePath()
{
    uint32_t size = 0;
    _NSGetExecutablePath (nullptr, &size);
    std::vector<char> buf (size + 1);
    if (_NSGetExecutablePath (buf.data(), &size) != 0) return {};
    std::error_code ec;
    const auto p = std::filesystem::canonical (std::filesystem::path (buf.data()), ec);
    return ec ? std::filesystem::path (buf.data()) : p;
}

} // namespace nxdesk::platform

//==============================================================================
// Story 7-11: the WebView window's lifecycle.

#include <objc/runtime.h>

namespace nxdesk::platform {
namespace {
std::function<void()> gReopen;

NSWindow* windowOf (void* view)
{
    if (view == nullptr) return nil;
    id v = (__bridge id) view;
    if ([v isKindOfClass: [NSWindow class]]) return (NSWindow*) v;
    if ([v isKindOfClass: [NSView class]])   return [(NSView*) v window];
    return nil;
}

// SWELL's app delegate does not implement the Dock's "reopen": added to its class at runtime rather
// than patching WDL.
BOOL opShouldHandleReopen (id, SEL, NSApplication*, BOOL)
{
    if (gReopen) gReopen();
    return NO;   // handled: AppKit must not try to open an untitled document
}
} // namespace

bool confirmQuit (void*, bool& dontAskAgain)
{
    @autoreleasepool
    {
        NSAlert* a = [[NSAlert alloc] init];
        a.messageText = @"Quit OpenPreamp?";
        a.informativeText = @"The sound stops, and the web app closes on every device connected to it.";
        [a addButtonWithTitle: @"Quit"];     // first = default (Return)
        [a addButtonWithTitle: @"Cancel"];   // Escape
        a.showsSuppressionButton = YES;
        a.suppressionButton.title = @"Don't ask again";
        const NSModalResponse r = [a runModal];
        const bool quit = r == NSAlertFirstButtonReturn;
        dontAskAgain = quit && a.suppressionButton.state == NSControlStateValueOn;
        return quit;
    }
}

void restoreWindow (void* view)
{
    NSWindow* w = windowOf (view);
    if (w == nil) return;
    if (w.miniaturized) [w deminiaturize: nil];
    [w makeKeyAndOrderFront: nil];
    if (@available (macOS 14.0, *)) [NSApp activate];
    else                            [NSApp activateIgnoringOtherApps: YES];
}

void setWindowBackground (void* view, unsigned char r, unsigned char g, unsigned char b)
{
    NSWindow* w = windowOf (view);
    if (w == nil) return;
    w.backgroundColor = [NSColor colorWithSRGBRed: r / 255.0 green: g / 255.0 blue: b / 255.0 alpha: 1.0];
    // The WKWebView iPlug2 creates is opaque (white, then the page): make it show the window instead.
    // drawsBackground is the KVC key iPlug2 itself uses for a transparent WebView.
    Class wk = NSClassFromString (@"WKWebView");
    NSMutableArray<NSView*>* todo = [NSMutableArray arrayWithObject: w.contentView];
    while (todo.count > 0)
    {
        NSView* v = todo.lastObject;
        [todo removeLastObject];
        if (wk != nil && [v isKindOfClass: wk]) [v setValue: @NO forKey: @"drawsBackground"];
        [todo addObjectsFromArray: v.subviews];
    }
}

void requestClose (void* view)
{
    NSWindow* w = windowOf (view);
    if (w == nil) return;
    // Later, not from inside the caller (a WebView message handler): the close may ask a question.
    dispatch_async (dispatch_get_main_queue(), ^{ [w performClose: nil]; });
}

bool getWindowFrame (void* view, Frame& out)
{
    NSWindow* w = windowOf (view);
    if (w == nil) return false;
    const NSRect r = w.frame;   // a minimised window still reports its normal frame
    out = Frame { (int) std::lround (r.origin.x), (int) std::lround (r.origin.y),
                  (int) std::lround (r.size.width), (int) std::lround (r.size.height), false };
    return out.w > 0 && out.h > 0;
}

bool setWindowFrame (void* view, const Frame& f)
{
    NSWindow* w = windowOf (view);
    if (w == nil || f.w < 360 || f.h < 300) return false;
    const NSRect r = NSMakeRect (f.x, f.y, f.w, f.h);
    // At least a 100 x 50 piece of the window (its title bar included) on a connected screen.
    bool onScreen = false;
    for (NSScreen* sc in [NSScreen screens])
    {
        const NSRect i = NSIntersectionRect (sc.visibleFrame, r);
        if (i.size.width >= 100 && i.size.height >= 50) { onScreen = true; break; }
    }
    if (! onScreen) return false;
    [w setFrame: r display: YES];
    return true;
}

bool systemEndingSession()
{
    // A logout / restart / shutdown sends the quit Apple event with a reason; Cmd+Q sends none.
    NSAppleEventDescriptor* ev = [[NSAppleEventManager sharedAppleEventManager] currentAppleEvent];
    if (ev == nil || ev.eventID != kAEQuitApplication) return false;
    NSAppleEventDescriptor* why = [ev attributeDescriptorForKeyword: kAEQuitReason];
    if (why == nil) return false;
    switch (why.enumCodeValue)
    {
        case kAELogOut: case kAEReallyLogOut: case kAERestart: case kAEShowRestartDialog:
        case kAEShutDown: case kAEShowShutdownDialog: return true;
        default: return false;
    }
}

void cancelTermination()
{
    // After NSTerminateLater, AppKit spins its run loop in the modal-panel mode until it gets the
    // answer: a block on the common modes reaches it (the GCD main queue would too, but this says so).
    CFRunLoopPerformBlock (CFRunLoopGetMain(), kCFRunLoopCommonModes, ^{ [NSApp replyToApplicationShouldTerminate: NO]; });
    CFRunLoopWakeUp (CFRunLoopGetMain());
}

void onDockReopen (std::function<void()> fn)
{
    gReopen = std::move (fn);
    id delegate = [NSApp delegate];
    if (delegate == nil) return;
    const SEL sel = @selector (applicationShouldHandleReopen:hasVisibleWindows:);
    if ([delegate respondsToSelector: sel]) return;   // already added (or someone handles it)
    class_addMethod ([delegate class], sel, (IMP) opShouldHandleReopen, "c@:@c");
}

} // namespace nxdesk::platform
