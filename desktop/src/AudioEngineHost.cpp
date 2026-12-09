// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// desktop/src/AudioEngineHost.cpp — see AudioEngineHost.h.
#include "AudioEngineHost.h"
#include "DenormalArm.h"
#include "Log.h"

// The engine header comes BEFORE RtAudio.h on purpose: on Windows RtAudio.h (built with
// __WINDOWS_WASAPI__/__WINDOWS_DS__) includes <windows.h>, and the engine's MeterShm.hpp must have
// defined NOGDI first, or <wingdi.h>'s ALTERNATE macro breaks the DSP enums (MSVC, CI run
// 40623096411). Same rule as SystemAudioCapture_win.cpp.
#include "host/DesktopHostProcess.h"   // nxhost::kMaxDevCh (platform-free)
#include "RtAudio.h"

#include <algorithm>
#include <chrono>
#include <cstring>

namespace nxdesk {

constexpr unsigned AudioEngineHost::kAllowedRates[2];

AudioEngineHost::AudioEngineHost (IAudioSink& sink) : sink_ (sink) {}
AudioEngineHost::~AudioEngineHost() { close(); }

std::vector<AudioApi> AudioEngineHost::apis()
{
    std::vector<RtAudio::Api> raw;
    RtAudio::getCompiledApi (raw);
    std::vector<AudioApi> out;
    for (auto a : raw)
        if (a != RtAudio::RTAUDIO_DUMMY)
            out.push_back ({ RtAudio::getApiName (a), RtAudio::getApiDisplayName (a) });
    return out;
}

std::string AudioEngineHost::apiKeyOf (const std::string& requested)
{
    if (! requested.empty() && RtAudio::getCompiledApiByName (requested) != RtAudio::UNSPECIFIED)
        return requested;
    const auto list = apis();
    return list.empty() ? std::string() : list.front().key;   // RtAudio's own preference order
}

std::vector<AudioDevice> AudioEngineHost::devices (const std::string& apiKey)
{
    std::vector<AudioDevice> out;
    const std::string key = apiKeyOf (apiKey);
    RtAudio probe (key.empty() ? RtAudio::UNSPECIFIED : RtAudio::getCompiledApiByName (key),
                   [] (RtAudioErrorType, const std::string& text) { log ("RtAudio: " + text); });
    probe.showWarnings (false);
    for (unsigned id : probe.getDeviceIds())   // RtAudio 6: ids are NOT 0..N-1
    {
        const RtAudio::DeviceInfo info = probe.getDeviceInfo (id);
        if (info.ID == 0 && info.name.empty()) continue;
        AudioDevice d;
        d.id = info.ID; d.name = info.name;
        d.inputs = info.inputChannels; d.outputs = info.outputChannels;
        d.defaultInput = info.isDefaultInput; d.defaultOutput = info.isDefaultOutput;
        d.sampleRates = info.sampleRates;
        out.push_back (std::move (d));
    }
    return out;
}

void AudioEngineHost::close()
{
    if (dac_)
    {
        if (dac_->isStreamRunning()) dac_->stopStream();
        if (dac_->isStreamOpen())    dac_->closeStream();
    }
    if (running_)
    {
        running_ = false;
        sink_.onStreamClosing();
    }
    dac_.reset();
    nIn_ = nOut_ = 0;
    rate_ = 0.0;
}

AudioEngineHost::OpenResult AudioEngineHost::open (const AudioChoice& choice)
{
    close();
    OpenResult r;

    const std::string key = apiKeyOf (choice.api);
    if (key.empty()) { r.message = "No audio driver compiled in."; return r; }
    const RtAudio::Api api = RtAudio::getCompiledApiByName (key);

    // No log() in this callback: it may run on the stream thread (review 2026-10-28). See pollError().
    dac_ = std::make_unique<RtAudio> (api, [this] (RtAudioErrorType, const std::string& text) { noteError (text); });
    dac_->showWarnings (false);

    // Resolve the names. Output: the named device, else the system default. Input: the named device,
    // else NONE — opening the default input means the laptop's built-in mic into Input A beside the
    // speakers, a howl at every launch (commit 3d64513).
    // A slow step is logged with its duration: open() runs in the app's constructor, before the
    // window (a 90 s startup was seen on macOS, 2026-12-01).
    auto timed = [] (const char* what, auto&& fn)
    {
        const auto t0 = std::chrono::steady_clock::now();
        auto res = fn();
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds> (std::chrono::steady_clock::now() - t0).count();
        if (ms >= 250) log (std::string ("AudioEngineHost: ") + what + " took " + std::to_string ((long long) ms) + " ms");
        return res;
    };
    const auto all = timed ("device enumeration", [&] { return devices (key); });
    const AudioDevice* outDev = nullptr;
    const AudioDevice* inDev  = nullptr;
    for (const auto& d : all)
    {
        if (! choice.output.empty() && d.name == choice.output && d.outputs > 0 && outDev == nullptr) outDev = &d;
        if (! choice.input.empty()  && d.name == choice.input  && d.inputs  > 0 && inDev  == nullptr) inDev  = &d;
    }
    if (outDev == nullptr)
    {
        for (const auto& d : all) if (d.defaultOutput && d.outputs > 0) { outDev = &d; break; }
        if (outDev == nullptr) for (const auto& d : all) if (d.outputs > 0) { outDev = &d; break; }
        if (! choice.output.empty())
            log ("AudioEngineHost: output device \"" + choice.output + "\" not found — using the default output");
    }
    if (outDev == nullptr) { r.message = "No audio output device is available."; dac_.reset(); return r; }
    if (inDev == nullptr && ! choice.input.empty())
        log ("AudioEngineHost: input device \"" + choice.input + "\" not found — running with no input");

    // Rate policy: the requested rate if the device(s) support it and it is allowed; else the allowed
    // rate they support, preferring 48 kHz; else refuse. Snapped ONCE — never re-requested in a loop.
    auto supports = [] (const AudioDevice* d, unsigned rate)
    {
        if (d == nullptr) return true;
        if (d->sampleRates.empty()) return true;   // some APIs list nothing: let the open decide
        return std::find (d->sampleRates.begin(), d->sampleRates.end(), rate) != d->sampleRates.end();
    };
    unsigned rate = 0;
    for (unsigned cand : { choice.sampleRate, 48000u, 44100u })
    {
        const bool allowed = std::find (std::begin (kAllowedRates), std::end (kAllowedRates), cand) != std::end (kAllowedRates);
        if (allowed && supports (outDev, cand) && supports (inDev, cand)) { rate = cand; break; }
    }
    if (rate == 0)
    {
        r.message = "\"" + outDev->name + "\" supports neither 44.1 nor 48 kHz. The engine is only verified "
                    "at those two rates, so audio is not running. Choose another device, or set the device "
                    "to 44.1 or 48 kHz in the OS.";
        dac_.reset();
        return r;
    }

    RtAudio::StreamParameters oP, iP;
    oP.deviceId = outDev->id;
    oP.nChannels = std::min<unsigned> (outDev->outputs, (unsigned) nxhost::kMaxDevCh);
    if (inDev)
    {
        iP.deviceId = inDev->id;
        iP.nChannels = std::min<unsigned> (inDev->inputs, (unsigned) nxhost::kMaxDevCh);
    }
    RtAudio::StreamOptions opts;
    opts.flags = RTAUDIO_NONINTERLEAVED;
    opts.streamName = "OpenPreamp";

    unsigned frames = std::clamp (choice.bufferFrames, 16u, 8192u);
    const RtAudioErrorType err = timed ("openStream", [&] {
        return dac_->openStream (&oP, inDev ? &iP : nullptr, RTAUDIO_FLOAT32, rate, &frames,
                                 &AudioEngineHost::rtCallback, this, &opts); });
    if (err != RTAUDIO_NO_ERROR)
    {
        r.message = "Could not open \"" + outDev->name + "\": " + dac_->getErrorText();
        dac_.reset();
        return r;
    }

    nIn_    = inDev ? (int) iP.nChannels : 0;
    nOut_   = (int) oP.nChannels;
    rate_   = (double) dac_->getStreamSampleRate();
    frames_ = frames;   // RtAudio may have adjusted it

    // Preallocated scratch (never in the callback): the duplex array the seam processes in place.
    scratchFrames_ = std::max (frames_, 4096u);
    scratch_.assign ((size_t) nxhost::kMaxDevCh * scratchFrames_, 0.0f);
    for (int c = 0; c < nxhost::kMaxDevCh; ++c) chans_[c] = scratch_.data() + (size_t) c * scratchFrames_;

    // running_ goes up BEFORE the sink hears about the stream: the sink's onStreamOpened() consults
    // isRunning() (EngineHost::refreshSystemCapture gates the system-audio capture on it), and it
    // stayed false here until the 2026-10-28 review — a port routed to "system" read silence at every
    // launch. It also makes a close() on a start failure call onStreamClosing().
    running_ = true;
    xruns_.store (0, std::memory_order_relaxed);
    errorFlag_.store (false, std::memory_order_relaxed);   // open-time errors were reported above
    timed ("onStreamOpened (system-audio capture, samples)", [&] {
        sink_.onStreamOpened (rate_, nIn_, nOut_, inDev ? inDev->name : std::string(), outDev->name); return 0; });

    if (timed ("startStream", [&] { return dac_->startStream(); }) != RTAUDIO_NO_ERROR)
    {
        r.message = "Could not start \"" + outDev->name + "\": " + dac_->getErrorText();
        close();
        errorFlag_.store (false, std::memory_order_relaxed);
        return r;
    }

    effective_.api = key;
    effective_.input = inDev ? inDev->name : std::string();
    effective_.output = outDev->name;
    effective_.sampleRate = (unsigned) rate_;
    effective_.bufferFrames = frames_;
    r.ok = true;
    if (rate != choice.sampleRate)
        r.message = "Sample rate snapped to " + std::to_string (rate) + " Hz.";
    log ("AudioEngineHost: " + RtAudio::getApiDisplayName (api) + " out \"" + outDev->name + "\" (" + std::to_string (nOut_)
         + " ch), in " + (inDev ? ("\"" + inDev->name + "\" (" + std::to_string (nIn_) + " ch)") : std::string ("none"))
         + ", " + std::to_string ((unsigned) rate_) + " Hz, " + std::to_string (frames_) + " frames");
    return r;
}

bool AudioEngineHost::streamAlive() const
{
    return running_ && dac_ != nullptr && dac_->isStreamRunning();
}

void AudioEngineHost::noteError (const std::string& text) noexcept
{
    // Stream / listener thread: a bounded copy into a fixed buffer, then a release-store. No lock,
    // no allocation, no log. The UI thread reads it under pollError().
    const size_t n = std::min (text.size(), sizeof errorText_ - 1);
    std::memcpy (errorText_, text.data(), n);
    errorText_[n] = 0;
    errorFlag_.store (true, std::memory_order_release);
}

bool AudioEngineHost::pollError (std::string& text)
{
    if (! errorFlag_.exchange (false, std::memory_order_acq_rel)) return false;
    text = errorText_;
    return true;
}

int AudioEngineHost::rtCallback (void* out, void* in, unsigned nFrames, double, unsigned status, void* user)
{
    auto* self = static_cast<AudioEngineHost*> (user);
    armFlushToZero();
    if (status != 0)   // RTAUDIO_INPUT_OVERFLOW / RTAUDIO_OUTPUT_UNDERFLOW: counted, shown by the launcher
        self->xruns_.fetch_add (1, std::memory_order_relaxed);

    auto* o = static_cast<float*> (out);
    auto* i = static_cast<const float*> (in);
    const int nIn = self->nIn_, nOut = self->nOut_;
    const int nCh = std::max (nIn, nOut);

    // Non-interleaved RtAudio buffers: channel c occupies [c*nFrames, (c+1)*nFrames). Chunked to the
    // preallocated scratch width; the seam sub-blocks to kMaxBlock itself.
    for (unsigned off = 0; off < nFrames; )
    {
        const unsigned F = std::min (nFrames - off, self->scratchFrames_);
        for (int c = 0; c < nIn; ++c)
            std::memcpy (self->chans_[c], i + (size_t) c * nFrames + off, F * sizeof (float));
        for (int c = nIn; c < nCh; ++c)
            std::memset (self->chans_[c], 0, F * sizeof (float));

        self->sink_.processDevice (self->chans_, nCh, (int) F, nIn, nOut);

        for (int c = 0; c < nOut; ++c)
            std::memcpy (o + (size_t) c * nFrames + off, self->chans_[c], F * sizeof (float));
        off += F;
    }
    return 0;
}

} // namespace nxdesk
