// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#pragma once
// desktop/src/AudioEngineHost.h — the desktop audio device, owned by OpenPreamp on RtAudio 6
// (story 7-10 D1). iPlug2's own IPlugAPPHost is neutralised (patch 0007): its channel count is tied
// to PLUG_CHANNEL_IO, it has no WASAPI, a fixed vector size and MIDI always on. This class opens a
// duplex float32 non-interleaved stream with ALL device channels (≤ nxhost::kMaxDevCh) and hands each
// callback to an IAudioSink as ONE in-place duplex array, exactly the shape the seam's
// nxhost::processDeviceBuffer expects. It knows nothing about the engine.
//
// Rates: only 44.1 / 48 kHz (Freeverb + MonoPredelay are not rate-safe at 96 kHz; deferred). The
// requested rate is snapped to the nearest allowed rate the device supports, ONCE, with no retry
// loop; a device supporting neither is refused with a message rather than run unverified.

#include "Settings.h"   // nxdesk::AudioChoice

#include <atomic>
#include <memory>
#include <string>
#include <vector>

class RtAudio;

namespace nxdesk {

struct AudioApi    { std::string key; std::string display; };          // RtAudio API name / display name
struct AudioDevice
{
    unsigned              id = 0;
    std::string           name;
    unsigned              inputs = 0, outputs = 0;
    bool                  defaultInput = false, defaultOutput = false;
    std::vector<unsigned> sampleRates;
};

class IAudioSink
{
public:
    virtual ~IAudioSink() = default;
    // Audio thread. `chans[c]` holds device input c on entry (c < nIn, zero otherwise) and must
    // hold device output c on return (c < nOut). nCh = max(nIn, nOut) ≤ kMaxDevCh. No alloc/lock/log.
    virtual void processDevice (float* const* chans, int nCh, int frames, int nIn, int nOut) noexcept = 0;
    // Caller's thread, BEFORE the stream starts (the desktop prepareToPlay).
    virtual void onStreamOpened (double sampleRate, int nIn, int nOut, const std::string& inputName, const std::string& outputName) = 0;
    // Caller's thread, after the stream stopped (the desktop releaseResources).
    virtual void onStreamClosing() = 0;
};

class AudioEngineHost
{
public:
    static constexpr unsigned kAllowedRates[2] = { 44100u, 48000u };

    explicit AudioEngineHost (IAudioSink& sink);
    ~AudioEngineHost();
    AudioEngineHost (const AudioEngineHost&) = delete;
    AudioEngineHost& operator= (const AudioEngineHost&) = delete;

    static std::vector<AudioApi> apis();                            // compiled-in RtAudio APIs
    std::vector<AudioDevice>     devices (const std::string& apiKey); // enumerate (empty key = default API)

    struct OpenResult { bool ok = false; std::string message; };     // message = error, or a note when ok
    OpenResult open (const AudioChoice& choice);                     // close + open + start
    void       close();

    bool        isRunning()    const noexcept { return running_; }   // opened by us and not closed
    bool        streamAlive()  const;                                // ... AND RtAudio still runs it (device unplug → false)
    double      sampleRate()   const noexcept { return rate_; }
    unsigned    bufferFrames() const noexcept { return frames_; }
    int         inputs()       const noexcept { return nIn_; }
    int         outputs()      const noexcept { return nOut_; }
    const AudioChoice& effective() const noexcept { return effective_; }   // what actually opened

    // Review 2026-10-28: the stream thread never logs. RtAudio's error callback (device disconnect,
    // backend failure — it runs on the stream or a listener thread) stores the text in a fixed buffer
    // and raises a flag; the UI thread polls it from its idle tick. Underruns are counted the same way.
    bool        pollError (std::string& text);                       // true once per raised error
    unsigned    xruns()        const noexcept { return xruns_.load (std::memory_order_relaxed); }

private:
    static int  rtCallback (void* out, void* in, unsigned nFrames, double, unsigned status, void* user);
    static std::string apiKeyOf (const std::string& requested);
    void        noteError (const std::string& text) noexcept;

    IAudioSink&              sink_;
    std::unique_ptr<RtAudio> dac_;
    std::vector<float>       scratch_;
    unsigned                 scratchFrames_ = 0;
    float*                   chans_[32] {};
    int                      nIn_ = 0, nOut_ = 0;
    double                   rate_ = 0.0;
    unsigned                 frames_ = 0;
    bool                     running_ = false;
    AudioChoice              effective_;
    std::atomic<bool>        errorFlag_ { false };
    char                     errorText_[256] {};
    std::atomic<unsigned>    xruns_ { 0 };
};

} // namespace nxdesk
