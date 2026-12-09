// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// desktop/src/EngineHost.cpp — see EngineHost.h. The ONLY desktop TU (besides the tests) that
// includes the engine.
#include "EngineHost.h"
#include "AudioEngineHost.h"
#include "Log.h"
#include "SystemAudioCapture.h"

#include "InputCore.h"
#include "ControlServer.h"
#include "host/AudioCallbackContract.h"
#include "host/Patchbay.h"
#include "host/DesktopHostProcess.h"
#include "host/RoutingService.h"
#include "dsp/sampletower/json.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>

namespace nxdesk {

struct EngineHost::Impl final : public IAudioSink
{
    Impl() : sysCapture (patchbay), audio (*this)
    {
        // Story 7.6 — declare the routable surface. The device facts follow in publishRoutingDevice()
        // on every stream open. Persistence is injected because RoutingService is platform-free;
        // it runs on the ControlServer thread, only after the host accepted the map.
        routing.attach (&patchbay);
        routing.setSystemAudioAvailable (SystemAudioCapture::platformSupported());
        routing.setPersist ([this] (const nxhost::ChannelMap& m)
        {
            saveChannelMap (m);
            captureDirty.store (true, std::memory_order_release);
        });
        ctrl.setRoutingProvider (&routing);
    }

    // ---- IAudioSink ------------------------------------------------------------------------------
    void processDevice (float* const* chans, int nCh, int frames, int nIn, int nOut) noexcept override
    {
        // The whole sub-block loop — gather/scatter, mono-fold, clear — lives in the shared,
        // test-driven seam (native_desktop_render_test). Nothing is added here on purpose.
        nxhost::processDeviceBuffer (core, patchbay, chans, nCh, frames, nIn, nOut);
    }

    void onStreamOpened (double sampleRate, int nIn, int nOut, const std::string&, const std::string& outputName) override
    {
        // The desktop analogue of render.cpp's setup(). The sample rate is re-applied at every open
        // (setSampleRate re-derives the rate-dependent state from the live parameters); the boot
        // DEFAULTS only once per process — the 7.4 host applied them at every prepareToPlay, so a
        // device / buffer change from the launcher wiped the operator's mix and desynced the bridge's
        // parameter mirror (review 2026-10-28).
        core.setSampleRate ((float) sampleRate);   // maps the meter shm on the first call (NEXUS_METERS_NAME must be set by now)
        if (! defaultsApplied) { core.applyDefaults(); defaultsApplied = true; }
        numInputs = nIn;
        numOutputs = nOut;
        deviceName = outputName;

        loadChannelMap();
        patchbay.resetLoopback();
        publishRoutingDevice();

        patchbay.resetSystemAudio();
        engineRate = sampleRate;
        refreshSystemCapture();

        if (! samplesLoaded) { core.loadSamples(); samplesLoaded = true; }   // one-shot, rate-independent
    }

    void onStreamClosing() override
    {
        sysCapture.stop();
        numInputs = numOutputs = 0;
        deviceName.clear();
        routing.setDevice ("", 0, 0, nullptr, nullptr);
    }

    // ---- capture ---------------------------------------------------------------------------------
    void refreshSystemCapture()
    {
        if (audio.isRunning() && patchbay.systemAudioRouted() && SystemAudioCapture::platformSupported()
            && ! systemCaptureWouldLoop())
        {
            if (! sysCapture.running() || sysCapture.rate() != engineRate)
                if (! sysCapture.start (engineRate))
                    log ("SystemAudioCapture: could not start — the port routed to system audio reads silence.");
        }
        else
            sysCapture.stop();
    }

    bool systemCaptureWouldLoop()
    {
        // Both shipped backends exclude our own process at the source and report an empty target, so
        // this is a no-op today; kept for any future backend that captures an endpoint mix.
        const std::string target = SystemAudioCapture::captureTargetName();
        if (target.empty() || deviceName.empty()) return false;
        auto lower = [] (std::string s) { for (auto& c : s) c = (char) std::tolower ((unsigned char) c); return s; };
        if (lower (target) != lower (deviceName)) return false;
        if (loopWarnedFor != target)
        {
            loopWarnedFor = target;
            log ("SystemAudioCapture: refusing to capture \"" + target + "\" because it is also this app's output device (feedback loop).");
        }
        return true;
    }

    // ---- patchbay.json (7.3 + 7.6) ---------------------------------------------------------------
    struct InN  { const char* name; nxhost::InPort  p; };
    struct OutN { const char* name; nxhost::OutPort p; };
    static constexpr InN kIn[] = {
        {"aL",nxhost::IN_A_L},{"aR",nxhost::IN_A_R},{"bL",nxhost::IN_B_L},{"bR",nxhost::IN_B_R},{"c",nxhost::IN_C},{"d",nxhost::IN_D},
        {"fxARetL",nxhost::IN_FXA_RET_L},{"fxARetR",nxhost::IN_FXA_RET_R},{"fxBRetL",nxhost::IN_FXB_RET_L},{"fxBRetR",nxhost::IN_FXB_RET_R} };
    static constexpr OutN kOut[] = {
        {"masterL",nxhost::OUT_MASTER_L},{"masterR",nxhost::OUT_MASTER_R},{"boothL",nxhost::OUT_BOOTH_L},{"boothR",nxhost::OUT_BOOTH_R},
        {"fxASendL",nxhost::OUT_FXA_SEND_L},{"fxASendR",nxhost::OUT_FXA_SEND_R},{"fxBSendL",nxhost::OUT_FXB_SEND_L},{"fxBSendR",nxhost::OUT_FXB_SEND_R} };

    void loadChannelMap()
    {
        using namespace nxhost;
        // Start from the device-adaptive default (dual-mono on a 1-input device, A silent on none,
        // internal FX loopback); the host-local JSON then OVERRIDES any port it names. Every invalid
        // field keeps the default and logs — loud, never silent misrouting.
        ChannelMap m = ChannelMap::desktopDefault (numInputs);

        std::string text;
        if (readFile (paths::patchbayFile(), text))
        {
            nlohmann::json root = nlohmann::json::parse (text, nullptr, false);
            if (! root.is_object())
                log ("patchbay.json: not a JSON object — using the default map");
            else
            {
                auto loopBus = [] (const nlohmann::json& r, const char* name, const char* dir, LoopBus& out) -> bool
                {
                    auto it = r.find ("bus");
                    if (it == r.end()) { log (std::string ("patchbay.json: ") + dir + " '" + name + "' src/dst=loopback but no 'bus' — keeping default"); return false; }
                    const std::string s = it->is_string() ? it->get<std::string>() : std::string();
                    if (s == "A") { out = LOOP_A; return true; }
                    if (s == "B") { out = LOOP_B; return true; }
                    log (std::string ("patchbay.json: ") + dir + " '" + name + "' bus='" + s + "' not 'A'/'B' — keeping default");
                    return false;
                };
                auto devCh = [] (const nlohmann::json& r, const char* name, const char* dir, int& out) -> bool
                {
                    auto it = r.find ("ch");
                    if (it == r.end()) { log (std::string ("patchbay.json: ") + dir + " '" + name + "' src/dst=device but no 'ch' — keeping default"); return false; }
                    // Type-check before the magnitude check: "ch":"left" or 2.9 must not become 0 / 2.
                    if (! it->is_number_integer()) { log (std::string ("patchbay.json: ") + dir + " '" + name + "' 'ch' is not an integer — keeping default"); return false; }
                    const int c = it->get<int>();
                    if (c < 0 || c >= kMaxDevCh) { log (std::string ("patchbay.json: ") + dir + " '" + name + "' ch=" + std::to_string (c) + " out of range [0," + std::to_string (kMaxDevCh) + ") — keeping default"); return false; }
                    out = c;
                    return true;
                };
                auto kindOf = [] (const nlohmann::json& r, const char* key) { auto it = r.find (key); return (it != r.end() && it->is_string()) ? it->get<std::string>() : std::string(); };

                if (auto ins = root.find ("inputs"); ins != root.end() && ins->is_object())
                    for (auto& e : kIn)
                        if (auto r = ins->find (e.name); r != ins->end() && r->is_object())
                        {
                            const std::string kind = kindOf (*r, "src");
                            int ch = 0;
                            if      (kind == "device")   { if (devCh (*r, e.name, "input", ch)) m.in[e.p] = InRoute{ SrcKind::Device, (uint8_t) ch, LOOP_NONE }; }
                            else if (kind == "loopback") { LoopBus b; if (loopBus (*r, e.name, "input", b)) m.in[e.p] = InRoute{ SrcKind::Loopback, 0, b }; }
                            else if (kind == "system")
                            {
                                m.in[e.p] = InRoute{ SrcKind::SystemLoopback, 0, LOOP_NONE };
                                if (! SystemAudioCapture::platformSupported())   // e.g. a file copied from a newer macOS
                                    log (std::string ("patchbay.json: input '") + e.name + "' is routed to system audio, which this OS cannot capture — it reads silence");
                            }
                            else if (kind == "silence")  m.in[e.p] = InRoute{ SrcKind::Silence, 0, LOOP_NONE };
                            else log (std::string ("patchbay.json: input '") + e.name + "' unknown src '" + kind + "' — keeping default");
                        }
                if (auto outs = root.find ("outputs"); outs != root.end() && outs->is_object())
                    for (auto& e : kOut)
                        if (auto r = outs->find (e.name); r != outs->end() && r->is_object())
                        {
                            const std::string kind = kindOf (*r, "dst");
                            int ch = 0;
                            if      (kind == "device")   { if (devCh (*r, e.name, "output", ch)) m.out[e.p] = OutRoute{ DstKind::Device, (uint8_t) ch, LOOP_NONE }; }
                            else if (kind == "loopback") { LoopBus b; if (loopBus (*r, e.name, "output", b)) m.out[e.p] = OutRoute{ DstKind::Loopback, 0, b }; }
                            else if (kind == "none")     m.out[e.p] = OutRoute{ DstKind::None, 0, LOOP_NONE };
                            else log (std::string ("patchbay.json: output '") + e.name + "' unknown dst '" + kind + "' — keeping default");
                        }
            }
        }
        // A half-routed stereo stage is silenced whole by the null-pair contract: warn, do not "fix".
        auto warnHalf = [&] (const char* stage, OutPort L, OutPort R)
        {
            if ((m.out[L].kind != DstKind::None) != (m.out[R].kind != DstKind::None))
                log (std::string ("patchbay.json: '") + stage + "' has only one channel routed — the whole stage is silenced (route both, or neither).");
        };
        warnHalf ("master",  OUT_MASTER_L,   OUT_MASTER_R);
        warnHalf ("booth",   OUT_BOOTH_L,    OUT_BOOTH_R);
        warnHalf ("fxASend", OUT_FXA_SEND_L, OUT_FXA_SEND_R);
        warnHalf ("fxBSend", OUT_FXB_SEND_L, OUT_FXB_SEND_R);

        patchbay.setMap (m);
    }

    void saveChannelMap (const nxhost::ChannelMap& m)
    {
        // The exact inverse of loadChannelMap(): EVERY port is written (the loader starts from a
        // device-adaptive default, so a sparse file would re-derive ports the operator set).
        // ControlServer thread — file IO only.
        using namespace nxhost;
        auto busName = [] (LoopBus b) { return b == LOOP_B ? "B" : "A"; };
        nlohmann::json ins = nlohmann::json::object(), outs = nlohmann::json::object();
        for (auto& e : kIn)
        {
            nlohmann::json r;
            switch (m.in[e.p].kind)
            {
                case SrcKind::Device:         r = { {"src","device"}, {"ch", (int) m.in[e.p].deviceCh} }; break;
                case SrcKind::Loopback:       r = { {"src","loopback"}, {"bus", busName (m.in[e.p].loop)} }; break;
                case SrcKind::SystemLoopback: r = { {"src","system"} }; break;
                case SrcKind::Silence:
                default:                      r = { {"src","silence"} }; break;
            }
            ins[e.name] = r;
        }
        for (auto& e : kOut)
        {
            nlohmann::json r;
            switch (m.out[e.p].kind)
            {
                case DstKind::Device:   r = { {"dst","device"}, {"ch", (int) m.out[e.p].deviceCh} }; break;
                case DstKind::Loopback: r = { {"dst","loopback"}, {"bus", busName (m.out[e.p].loop)} }; break;
                case DstKind::None:
                default:                r = { {"dst","none"} }; break;
            }
            outs[e.name] = r;
        }
        nlohmann::json root = { {"schema_version", 1}, {"inputs", ins}, {"outputs", outs} };
        if (! writeFileAtomic (paths::patchbayFile(), root.dump (2) + "\n"))
            log ("EngineHost: the routing is live but was NOT saved to " + pathToUtf8 (paths::patchbayFile()));
    }

    void publishRoutingDevice()
    {
        // RtAudio exposes no per-channel names (accepted regression, story 7-10 AC 4): synthesised
        // 1-based "Input N" / "Output N", indexed exactly as the callback buffer.
        if (deviceName.empty()) { routing.setDevice ("", 0, 0, nullptr, nullptr); return; }
        std::vector<std::string> inHold, outHold;
        for (int i = 0; i < numInputs;  ++i) inHold.push_back  ("Input "  + std::to_string (i + 1));
        for (int i = 0; i < numOutputs; ++i) outHold.push_back ("Output " + std::to_string (i + 1));
        std::vector<const char*> inPtr, outPtr;
        for (auto& s : inHold)  inPtr.push_back (s.c_str());
        for (auto& s : outHold) outPtr.push_back (s.c_str());
        routing.setDevice (deviceName.c_str(), numInputs, numOutputs,
                           inPtr.empty() ? nullptr : inPtr.data(), outPtr.empty() ? nullptr : outPtr.data());
    }

    InputCore              core;
    ControlServer          ctrl;
    nxhost::Patchbay       patchbay;
    nxhost::RoutingService routing;
    SystemAudioCapture     sysCapture;
    AudioEngineHost        audio;
    std::atomic<bool>      captureDirty { false };
    int                    numInputs = 0, numOutputs = 0;
    bool                   samplesLoaded = false;
    bool                   defaultsApplied = false;   // boot defaults: first open only
    double                 engineRate = 48000.0;
    std::string            deviceName;
    std::string            loopWarnedFor;
};

constexpr EngineHost::Impl::InN  EngineHost::Impl::kIn[];
constexpr EngineHost::Impl::OutN EngineHost::Impl::kOut[];

EngineHost::EngineHost() : impl_ (std::make_unique<Impl>()) {}
EngineHost::~EngineHost() { shutdown(); }

bool EngineHost::startControlServer()
{
    const bool ok = impl_->ctrl.start (impl_->core);
    if (! ok) log ("EngineHost: ControlServer failed to bind :51099 — the web UI will show meters but cannot change parameters.");
    return ok;
}

EngineHost::OpenResult EngineHost::openAudio (const AudioChoice& choice)
{
    const auto r = impl_->audio.open (choice);
    return { r.ok, r.message };
}

void EngineHost::closeAudio()                  { impl_->audio.close(); }
bool EngineHost::audioRunning() const          { return impl_->audio.isRunning(); }
bool EngineHost::audioStreamAlive() const      { return impl_->audio.streamAlive(); }
double EngineHost::sampleRate() const          { return impl_->audio.sampleRate(); }
unsigned EngineHost::bufferFrames() const      { return impl_->audio.bufferFrames(); }
bool EngineHost::pollAudioError (std::string& text) { return impl_->audio.pollError (text); }
unsigned EngineHost::audioXruns() const        { return impl_->audio.xruns(); }
int EngineHost::inputs() const                 { return impl_->audio.inputs(); }
int EngineHost::outputs() const                { return impl_->audio.outputs(); }
const AudioChoice& EngineHost::effectiveAudio() const { return impl_->audio.effective(); }
std::vector<AudioApi> EngineHost::audioApis() const  { return AudioEngineHost::apis(); }
std::vector<AudioDevice> EngineHost::audioDevices (const std::string& apiKey) const { return impl_->audio.devices (apiKey); }
bool EngineHost::systemLoopbackSupported() const { return SystemAudioCapture::platformSupported(); }
bool EngineHost::systemCapturePermissionMissing() const { return impl_->sysCapture.permissionMissing(); }

bool EngineHost::pollCaptureChange()
{
    if (! impl_->captureDirty.exchange (false, std::memory_order_acq_rel)) return false;
    impl_->refreshSystemCapture();
    return true;
}

void EngineHost::shutdown()
{
    if (! impl_) return;
    impl_->ctrl.setRoutingProvider (nullptr);   // the socket thread must not reach routing once we tear down
    impl_->ctrl.stop();                         // unblock accept() + join (bounded)
    impl_->audio.close();
}

} // namespace nxdesk
