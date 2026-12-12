// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// desktop/src/Updater_stub.cpp — no self-update in this build (OPENPREAMP_UPDATER=OFF).
#include "Updater.h"

namespace nxdesk::updater {
void start (std::function<void()>) {}
bool available() { return false; }
void checkNow() {}
void stop() {}
} // namespace nxdesk::updater
