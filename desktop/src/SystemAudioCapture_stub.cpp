// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// desktop/src/SystemAudioCapture_stub.cpp — fallback for OSes without a capture backend (Linux is
// not built in v1; its PipeWire/PulseAudio ".monitor" would be routed as a normal Device input).
#include "SystemAudioCapture.h"

struct SystemAudioCapture::Impl { explicit Impl (nxhost::Patchbay&) {} };

SystemAudioCapture::SystemAudioCapture (nxhost::Patchbay& pb) : impl_ (std::make_unique<Impl> (pb)), pb_ (pb) {}
SystemAudioCapture::~SystemAudioCapture() = default;
bool SystemAudioCapture::platformSupported() { return false; }
std::string SystemAudioCapture::captureTargetName() { return {}; }
bool SystemAudioCapture::start (double) { return false; }
void SystemAudioCapture::stop() {}
bool SystemAudioCapture::running() const { return false; }
double SystemAudioCapture::rate() const { return 0.0; }
bool SystemAudioCapture::permissionMissing() const { return false; }
