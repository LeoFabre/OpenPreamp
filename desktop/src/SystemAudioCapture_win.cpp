// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// desktop/src/SystemAudioCapture_win.cpp — story 7.8's Windows process-loopback backend, ported off the 7.1
// framework (story 7-10 Task 5): its logger → nxdesk::log, nothing else changed from commit d43c98b.
//
// Captures what EVERY OTHER process is playing — our own process tree excluded — through WASAPI
// process loopback (VIRTUAL_AUDIO_DEVICE_PROCESS_LOOPBACK + PROCESS_LOOPBACK_MODE_EXCLUDE_TARGET_
// PROCESS_TREE, Windows 10 2004 / build 19041+), and pushes it into the Patchbay's system-audio SPSC
// ring. Runs on its own thread; the audio thread only drains the ring.
//
// What Windows CANNOT do: mute the other apps locally while still capturing them. A session muted in
// the volume mixer is muted BEFORE the process-loopback tap, so the capture goes silent too. To hear
// system audio only once, through the preamp, make an output you do not listen to the Windows
// default device and give the app your real speakers.
//
// Format: process-loopback clients do not implement GetMixFormat (E_NOTIMPL), so we ASK for 32-bit
// float stereo at the engine rate and let AUTOCONVERTPCM do the conversion — no resampler.
//
// Not built on the machine that wrote it: CI (desktop-windows.yml) is its compile gate.

#include "SystemAudioCapture.h"   // FIRST: brings NOGDI/NOBITMAP before <windows.h>
#include "Log.h"

#include <atomic>
#include <thread>
#include <vector>

#include <windows.h>
#include <objidl.h>        // IAgileObject
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <audioclientactivationparams.h>
#include <mmreg.h>
#include <avrt.h>

namespace {

template <class T> void safeRelease (T*& p) { if (p) { p->Release(); p = nullptr; } }

void logFail (const char* step, HRESULT hr)
{
    char buf[32];
    std::snprintf (buf, sizeof buf, "0x%08lx", (unsigned long) hr);
    nxdesk::log (std::string ("SystemAudioCapture: ") + step + " failed (HRESULT " + buf + ")");
}

// ActivateAudioInterfaceAsync completes on a system thread and REQUIRES an agile handler.
class ActivationHandler final : public IActivateAudioInterfaceCompletionHandler, public IAgileObject
{
public:
    ActivationHandler() : done_ (CreateEventW (nullptr, TRUE, FALSE, nullptr)) {}
    bool wait (DWORD ms) const { return done_ != nullptr && WaitForSingleObject (done_, ms) == WAIT_OBJECT_0; }
    STDMETHODIMP ActivateCompleted (IActivateAudioInterfaceAsyncOperation*) override { SetEvent (done_); return S_OK; }
    STDMETHODIMP QueryInterface (REFIID riid, void** out) override
    {
        if (out == nullptr) return E_POINTER;
        if (riid == __uuidof (IUnknown) || riid == __uuidof (IActivateAudioInterfaceCompletionHandler))
            *out = static_cast<IActivateAudioInterfaceCompletionHandler*> (this);
        else if (riid == __uuidof (IAgileObject))
            *out = static_cast<IAgileObject*> (this);
        else { *out = nullptr; return E_NOINTERFACE; }
        AddRef();
        return S_OK;
    }
    STDMETHODIMP_(ULONG) AddRef() override  { return (ULONG) ++refs_; }
    STDMETHODIMP_(ULONG) Release() override { const ULONG r = (ULONG) --refs_; if (r == 0) delete this; return r; }
private:
    ~ActivationHandler() { if (done_) CloseHandle (done_); }
    std::atomic<long> refs_ { 1 };
    HANDLE done_;
};

HRESULT activateProcessLoopback (IAudioClient** client)
{
    AUDIOCLIENT_ACTIVATION_PARAMS ap {};
    ap.ActivationType = AUDIOCLIENT_ACTIVATION_TYPE_PROCESS_LOOPBACK;
    ap.ProcessLoopbackParams.TargetProcessId     = GetCurrentProcessId();
    ap.ProcessLoopbackParams.ProcessLoopbackMode = PROCESS_LOOPBACK_MODE_EXCLUDE_TARGET_PROCESS_TREE;

    PROPVARIANT pv;
    PropVariantInit (&pv);
    pv.vt             = VT_BLOB;
    pv.blob.cbSize    = sizeof (ap);
    pv.blob.pBlobData = reinterpret_cast<BYTE*> (&ap);

    auto* handler = new ActivationHandler();
    IActivateAudioInterfaceAsyncOperation* op = nullptr;
    HRESULT hr = ActivateAudioInterfaceAsync (VIRTUAL_AUDIO_DEVICE_PROCESS_LOOPBACK, __uuidof (IAudioClient), &pv, handler, &op);
    if (SUCCEEDED (hr))
    {
        if (! handler->wait (5000)) hr = HRESULT_FROM_WIN32 (ERROR_TIMEOUT);
        else
        {
            HRESULT activateHr = E_FAIL;
            IUnknown* unk = nullptr;
            hr = op->GetActivateResult (&activateHr, &unk);
            if (SUCCEEDED (hr)) hr = activateHr;
            if (SUCCEEDED (hr) && unk != nullptr)
                hr = unk->QueryInterface (__uuidof (IAudioClient), reinterpret_cast<void**> (client));
            safeRelease (unk);
        }
    }
    safeRelease (op);
    handler->Release();
    return hr;   // pv is NOT PropVariantClear'd: its blob points at the stack `ap`, not CoTaskMem
}

} // namespace

struct SystemAudioCapture::Impl
{
    explicit Impl (nxhost::Patchbay& p) : pb (p) {}

    nxhost::Patchbay& pb;
    std::thread       th;
    std::atomic<bool> run { false };
    double            engineRate = 48000.0;

    void threadMain()
    {
        const bool coOk = SUCCEEDED (CoInitializeEx (nullptr, COINIT_MULTITHREADED));
        IAudioClient*        client = nullptr;
        IAudioCaptureClient* cap    = nullptr;
        HANDLE               ready  = nullptr;
        HANDLE               mmcss  = nullptr;

        auto cleanup = [&]
        {
            if (client) client->Stop();
            if (mmcss)  AvRevertMmThreadCharacteristics (mmcss);
            if (ready)  CloseHandle (ready);
            safeRelease (cap);
            safeRelease (client);
            if (coOk)   CoUninitialize();
            run.store (false, std::memory_order_relaxed);
        };

        HRESULT hr = activateProcessLoopback (&client);
        if (FAILED (hr)) { logFail ("process-loopback activation (needs Windows 10 2004+)", hr); cleanup(); return; }

        WAVEFORMATEX fmt {};
        fmt.wFormatTag      = WAVE_FORMAT_IEEE_FLOAT;
        fmt.nChannels       = 2;
        fmt.nSamplesPerSec  = static_cast<DWORD> (engineRate);
        fmt.wBitsPerSample  = 32;
        fmt.nBlockAlign     = static_cast<WORD> (fmt.nChannels * fmt.wBitsPerSample / 8);
        fmt.nAvgBytesPerSec = fmt.nSamplesPerSec * fmt.nBlockAlign;

        const REFERENCE_TIME kBufDuration = 200'000;   // 20 ms
        hr = client->Initialize (AUDCLNT_SHAREMODE_SHARED,
                                 AUDCLNT_STREAMFLAGS_LOOPBACK | AUDCLNT_STREAMFLAGS_EVENTCALLBACK
                                     | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY,
                                 kBufDuration, 0, &fmt, nullptr);
        if (FAILED (hr)) { logFail ("IAudioClient::Initialize", hr); cleanup(); return; }

        ready = CreateEventW (nullptr, FALSE, FALSE, nullptr);
        if (ready == nullptr || FAILED (hr = client->SetEventHandle (ready))) { logFail ("SetEventHandle", hr); cleanup(); return; }

        hr = client->GetService (__uuidof (IAudioCaptureClient), reinterpret_cast<void**> (&cap));
        if (FAILED (hr)) { logFail ("GetService(IAudioCaptureClient)", hr); cleanup(); return; }

        if (FAILED (hr = client->Start())) { logFail ("IAudioClient::Start", hr); cleanup(); return; }

        nxdesk::log ("SystemAudioCapture: started (process loopback, own process excluded, " + std::to_string ((int) fmt.nSamplesPerSec) + " Hz)");

        DWORD taskIndex = 0;
        mmcss = AvSetMmThreadCharacteristicsW (L"Pro Audio", &taskIndex);

        std::vector<float> outL (8192), outR (8192);
        while (run.load (std::memory_order_relaxed))
        {
            if (WaitForSingleObject (ready, 100) != WAIT_OBJECT_0) continue;   // bounded: stop() is honoured
            UINT32 packet = 0;
            if (FAILED (cap->GetNextPacketSize (&packet))) break;
            while (packet != 0)
            {
                BYTE*  data   = nullptr;
                UINT32 frames = 0;
                DWORD  flags  = 0;
                hr = cap->GetBuffer (&data, &frames, &flags, nullptr, nullptr);
                if (FAILED (hr)) { run.store (false, std::memory_order_relaxed); break; }
                if (frames > outL.size()) { outL.resize (frames); outR.resize (frames); }   // rare, off the audio thread
                const bool silent = (flags & AUDCLNT_BUFFERFLAGS_SILENT) != 0 || data == nullptr;
                const float* in = reinterpret_cast<const float*> (data);
                for (UINT32 f = 0; f < frames; ++f)
                {
                    outL[f] = silent ? 0.0f : in[2 * f];
                    outR[f] = silent ? 0.0f : in[2 * f + 1];
                }
                cap->ReleaseBuffer (frames);
                pb.pushSystemAudio (outL.data(), outR.data(), static_cast<unsigned> (frames));
                if (FAILED (cap->GetNextPacketSize (&packet))) packet = 0;
            }
        }
        cleanup();
    }
};

SystemAudioCapture::SystemAudioCapture (nxhost::Patchbay& pb) : impl_ (std::make_unique<Impl> (pb)), pb_ (pb) {}
SystemAudioCapture::~SystemAudioCapture() { stop(); }
bool SystemAudioCapture::platformSupported() { return true; }   // activation fails (logged) before 10 2004
std::string SystemAudioCapture::captureTargetName() { return {}; }   // our own process tree is excluded at the source

bool SystemAudioCapture::start (double engineRate)
{
    stop();
    pb_.resetSystemAudio();
    impl_->engineRate = engineRate;
    impl_->run.store (true, std::memory_order_relaxed);
    impl_->th = std::thread ([this] { impl_->threadMain(); });
    return true;
}

void SystemAudioCapture::stop()
{
    impl_->run.store (false, std::memory_order_relaxed);
    if (impl_->th.joinable()) impl_->th.join();
}

bool SystemAudioCapture::running() const { return impl_->run.load (std::memory_order_relaxed); }
double SystemAudioCapture::rate() const { return running() ? impl_->engineRate : 0.0; }
bool SystemAudioCapture::permissionMissing() const { return false; }   // no permission prompt on Windows
