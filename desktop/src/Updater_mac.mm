// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// desktop/src/Updater_mac.mm — Sparkle 2. The feed URL and the public key are in Info.plist (SUFeedURL,
// SUPublicEDKey), written by CMake at build time; Sparkle reads them from there only.
#include "Updater.h"

#import <Foundation/Foundation.h>
#import <Sparkle/Sparkle.h>

@interface NXUpdaterDelegate : NSObject <SPUUpdaterDelegate>
@property (nonatomic, copy) void (^beforeRelaunch)(void);
@end

@implementation NXUpdaterDelegate
// Sparkle is about to terminate the app to install: let it through the quit confirmation.
- (void) updaterWillRelaunchApplication:(SPUUpdater*) updater { if (self.beforeRelaunch) self.beforeRelaunch(); }
@end

namespace nxdesk::updater {

static SPUStandardUpdaterController* gController = nil;
static NXUpdaterDelegate* gDelegate = nil;

void start (std::function<void()> quitForUpdate)
{
    if (gController) return;
    gDelegate = [NXUpdaterDelegate new];
    auto fn = std::make_shared<std::function<void()>> (std::move (quitForUpdate));
    gDelegate.beforeRelaunch = ^{ if (*fn) (*fn)(); };
    gController = [[SPUStandardUpdaterController alloc] initWithStartingUpdater:YES
                                                                updaterDelegate:gDelegate
                                                             userDriverDelegate:nil];
}

bool available() { return gController != nil; }

void checkNow() { if (gController) [gController checkForUpdates:nil]; }

void stop() {}   // Sparkle tears itself down with the process

} // namespace nxdesk::updater
