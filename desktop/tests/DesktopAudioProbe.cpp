// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// desktop/tests/DesktopAudioProbe.cpp — the diagnostic report tool (story 7.7's Windows pass), re-
// targeted to RtAudio (story 7-10 Task 7). NOT a test: every answer depends on the machine's sound
// cards. Prints the compiled APIs, every device with its channel counts and rates, the default
// devices, and the capture backend's view. Read it, do not assert on it.
#include "AudioEngineHost.h"
#include "SystemAudioCapture.h"

#include <cstdio>

int main()
{
    std::printf ("=== OpenPreamp desktop audio probe (RtAudio) ===\n");
    for (const auto& api : nxdesk::AudioEngineHost::apis())
    {
        std::printf ("\n[%s] %s\n", api.key.c_str(), api.display.c_str());
        nxhost::Patchbay pb;
        struct NullSink final : nxdesk::IAudioSink
        {
            void processDevice (float* const*, int, int, int, int) noexcept override {}
            void onStreamOpened (double, int, int, const std::string&, const std::string&) override {}
            void onStreamClosing() override {}
        } sink;
        nxdesk::AudioEngineHost host (sink);
        for (const auto& d : host.devices (api.key))
        {
            std::printf ("  id %u  \"%s\"  in %u  out %u%s%s  rates:", d.id, d.name.c_str(), d.inputs, d.outputs,
                         d.defaultInput ? "  [default in]" : "", d.defaultOutput ? "  [default out]" : "");
            for (unsigned r : d.sampleRates) std::printf (" %u", r);
            std::printf ("\n");
        }
    }
    std::printf ("\nsystem capture: platformSupported=%d captureTargetName=\"%s\"\n",
                 SystemAudioCapture::platformSupported() ? 1 : 0, SystemAudioCapture::captureTargetName().c_str());
    return 0;
}
