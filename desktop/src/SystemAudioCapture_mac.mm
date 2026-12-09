// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// desktop/src/SystemAudioCapture_mac.mm — story 7.8's macOS Core Audio process-tap backend, ported off the 7.1
// framework (story 7-10 Task 5): its Lagrange interpolator → WDL_Resampler (input-driven), its logger →
// nxdesk::log. The tap/aggregate code is commit 3d64513's, unchanged.
//
// Captures a system-wide stereo mixdown of all OTHER processes' output (CATapDescription global tap
// excluding our pid) via a private aggregate device with an IOProc, resamples to the engine rate,
// and pushes into the Patchbay's system-audio ring. Requires macOS 14.2+ (the process-tap API).
//
// The tap MUTES what it captures (CATapMutedWhenTapped): while the capture runs, every other process
// is silenced on the real output and heard only THROUGH the preamp — unmuted, the user hears each
// sound twice (direct + processed a buffer later, a comb filter). The mute lives only as long as the
// tap, so quitting or crashing gives the system its normal audio back. TCC: the first run prompts
// once for audio capture (NSAudioCaptureUsageDescription in Info.plist).

#include "SystemAudioCapture.h"
#include "Log.h"

#import <Foundation/Foundation.h>
#import <CoreAudio/CoreAudio.h>
#import <CoreAudio/CATapDescription.h>
#import <CoreAudio/AudioHardwareTapping.h>

#include "resample.h"   // WDL_Resampler (iplug2/WDL)

#include <atomic>
#include <chrono>
#include <cmath>
#include <dlfcn.h>
#include <vector>

namespace {
constexpr int kMaxIoFrames = 16384;   // scratch ceiling per IOProc block (device buffers are far smaller)

// A Core Audio call that takes longer than this is logged with its duration: the capture runs in the
// app's constructor, and a slow step delays the whole startup (seen: 90 s, 2026-12-01).
struct SlowStep
{
    const char* what;
    std::chrono::steady_clock::time_point t0 = std::chrono::steady_clock::now();
    explicit SlowStep (const char* w) : what (w) {}
    ~SlowStep()
    {
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds> (std::chrono::steady_clock::now() - t0).count();
        if (ms >= 250) nxdesk::log (std::string ("SystemAudioCapture: ") + what + " took " + std::to_string ((long long) ms) + " ms");
    }
};

// The system-audio permission, asked of TCC itself: Core Audio has no public call for it, and a tap
// created without it starts "fine" and reads silence. TCCAccessPreflight is private SPI (the one the
// open-source AudioCap sample uses): 0 granted, 1 denied, 2 not decided. Absent = assume granted
// (the behaviour before this check).
bool audioCapturePermitted()
{
    using Preflight = int (*) (CFStringRef, CFDictionaryRef);
    static Preflight fn = [] {
        void* h = dlopen ("/System/Library/PrivateFrameworks/TCC.framework/Versions/A/TCC", RTLD_NOW);
        return h ? (Preflight) dlsym (h, "TCCAccessPreflight") : (Preflight) nullptr;
    }();
    return fn == nullptr || fn (CFSTR ("kTCCServiceAudioCapture"), nullptr) == 0;
}

bool fail (const char* step, OSStatus err)
{
    nxdesk::log (std::string ("SystemAudioCapture: ") + step + " failed (OSStatus " + std::to_string ((int) err) + ")");
    return false;
}
}

struct SystemAudioCapture::Impl
{
    explicit Impl (nxhost::Patchbay& p) : pb (p) {}

    nxhost::Patchbay& pb;
    std::atomic<bool> active { false };
    std::atomic<bool> permissionMissing { false };
    double            engineRate  = 48000.0;
    double            captureRate = 48000.0;
    UInt32            channels    = 2;
    bool              interleaved = true;
    bool              resample    = false;

    AudioObjectID       tapID  = kAudioObjectUnknown;
    AudioObjectID       aggID  = kAudioObjectUnknown;
    AudioDeviceIOProcID procID = nullptr;

    // One stereo-interleaved resampler, fed what the IOProc hands us (input-driven), preallocated.
    WDL_Resampler       rs;
    std::vector<double> rsOut;
    std::vector<float>  outL, outR;

    static OSStatus ioProc (AudioObjectID, const AudioTimeStamp*, const AudioBufferList* inInputData,
                            const AudioTimeStamp*, AudioBufferList*, const AudioTimeStamp*, void* client)
    {
        auto* self = static_cast<Impl*> (client);
        if (self == nullptr || inInputData == nullptr || inInputData->mNumberBuffers == 0) return noErr;

        const AudioBuffer& b0 = inInputData->mBuffers[0];
        const UInt32 ch = self->channels ? self->channels : 1;
        const UInt32 frames = self->interleaved ? (b0.mDataByteSize / (UInt32) (sizeof (float) * ch))
                                                : (b0.mDataByteSize / (UInt32) sizeof (float));
        if (frames == 0 || (int) frames > kMaxIoFrames) return noErr;

        const float* l = static_cast<const float*> (b0.mData);
        const float* r = l;
        UInt32 stride = 1, rOff = 0;
        if (self->interleaved) { stride = ch; rOff = (ch > 1) ? 1 : 0; }
        else if (inInputData->mNumberBuffers > 1) r = static_cast<const float*> (inInputData->mBuffers[1].mData);

        if (! self->resample)
        {
            for (UInt32 f = 0; f < frames; ++f) { self->outL[f] = l[f * stride]; self->outR[f] = r[f * stride + rOff]; }
            self->pb.pushSystemAudio (self->outL.data(), self->outR.data(), (unsigned) frames);
            return noErr;
        }

        // Input-driven: tell the resampler how much input we HAVE, fill its buffer, drain the output.
        WDL_ResampleSample* in = nullptr;
        const int want = self->rs.ResamplePrepare ((int) frames, 2, &in);
        const int take = std::min (want, (int) frames);
        for (int f = 0; f < take; ++f) { in[2 * f] = l[f * stride]; in[2 * f + 1] = r[f * stride + rOff]; }
        const int got = self->rs.ResampleOut (self->rsOut.data(), take, (int) self->rsOut.size() / 2, 2);
        if (got > 0)
        {
            for (int f = 0; f < got; ++f) { self->outL[f] = (float) self->rsOut[2 * f]; self->outR[f] = (float) self->rsOut[2 * f + 1]; }
            self->pb.pushSystemAudio (self->outL.data(), self->outR.data(), (unsigned) got);
        }
        return noErr;
    }

    void teardown()
    {
        if (aggID != kAudioObjectUnknown && procID != nullptr)
        {
            AudioDeviceStop (aggID, procID);
            AudioDeviceDestroyIOProcID (aggID, procID);
            procID = nullptr;
        }
        if (aggID != kAudioObjectUnknown) { AudioHardwareDestroyAggregateDevice (aggID); aggID = kAudioObjectUnknown; }
        if (tapID != kAudioObjectUnknown) { AudioHardwareDestroyProcessTap (tapID); tapID = kAudioObjectUnknown; }
        active.store (false, std::memory_order_relaxed);
    }

    bool setup (double engRate)
    {
        engineRate = engRate;
        permissionMissing.store (false, std::memory_order_relaxed);
        pb.resetSystemAudio();

        @autoreleasepool
        {
            // 1. A stereo mixdown of every process EXCEPT OURSELVES (else master out → tap → Input A →
            //    master out: a closed feedback loop with no cable, found 2026-07-28).
            NSArray* exclude = @[];
            {
                pid_t self = getpid();
                AudioObjectID selfObj = kAudioObjectUnknown;
                UInt32 sz = sizeof (selfObj);
                AudioObjectPropertyAddress xlate { kAudioHardwarePropertyTranslatePIDToProcessObject,
                                                   kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain };
                SlowStep st ("TranslatePIDToProcessObject");
                if (AudioObjectGetPropertyData (kAudioObjectSystemObject, &xlate, sizeof (self), &self, &sz, &selfObj) == noErr
                    && selfObj != kAudioObjectUnknown)
                    exclude = @[ @(selfObj) ];
            }
            CATapDescription* desc = [[CATapDescription alloc] initStereoGlobalTapButExcludeProcesses: exclude];
            if (desc == nil) return fail ("CATapDescription", 0);
            desc.name = @"OpenPreamp System Capture";
            desc.muteBehavior = CATapMutedWhenTapped;

            SlowStep stTap ("AudioHardwareCreateProcessTap");
            if (OSStatus e = AudioHardwareCreateProcessTap (desc, &tapID); e != noErr || tapID == kAudioObjectUnknown)
                return fail ("AudioHardwareCreateProcessTap", e);

            // 2. The tap's UID, to reference it from the aggregate device.
            CFStringRef tapUID = nullptr;
            AudioObjectPropertyAddress uidAddr { kAudioTapPropertyUID, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain };
            UInt32 uidSz = sizeof (tapUID);
            if (OSStatus e = AudioObjectGetPropertyData (tapID, &uidAddr, 0, nullptr, &uidSz, &tapUID); e != noErr || tapUID == nullptr)
                { teardown(); return fail ("kAudioTapPropertyUID", e); }

            // 3. A PRIVATE aggregate device wrapping just this tap (auto-starts the tap).
            NSString* aggUID = [NSString stringWithFormat: @"OpenPreamp.SysCap.%@", [[NSUUID UUID] UUIDString]];
            NSDictionary* tapEntry = @{ @(kAudioSubTapUIDKey): (__bridge NSString*) tapUID,
                                        @(kAudioSubTapDriftCompensationKey): @YES };
            NSDictionary* aggDesc = @{ @(kAudioAggregateDeviceUIDKey):          aggUID,
                                       @(kAudioAggregateDeviceIsPrivateKey):    @YES,
                                       @(kAudioAggregateDeviceTapAutoStartKey): @YES,
                                       @(kAudioAggregateDeviceTapListKey):      @[ tapEntry ] };
            CFRelease (tapUID);

            SlowStep stAgg ("AudioHardwareCreateAggregateDevice");
            if (OSStatus e = AudioHardwareCreateAggregateDevice ((__bridge CFDictionaryRef) aggDesc, &aggID); e != noErr || aggID == kAudioObjectUnknown)
                { teardown(); return fail ("AudioHardwareCreateAggregateDevice", e); }

            // 4. The aggregate's input stream format drives the resampler.
            AudioStreamBasicDescription asbd {};
            AudioObjectPropertyAddress fmtAddr { kAudioDevicePropertyStreamFormat, kAudioObjectPropertyScopeInput, kAudioObjectPropertyElementMain };
            UInt32 fmtSz = sizeof (asbd);
            if (OSStatus e = AudioObjectGetPropertyData (aggID, &fmtAddr, 0, nullptr, &fmtSz, &asbd); e != noErr)
                { teardown(); return fail ("kAudioDevicePropertyStreamFormat", e); }
            captureRate = asbd.mSampleRate > 0 ? asbd.mSampleRate : engineRate;
            channels    = asbd.mChannelsPerFrame ? asbd.mChannelsPerFrame : 2;
            interleaved = (asbd.mFormatFlags & kAudioFormatFlagIsNonInterleaved) == 0;

            // 5. Preallocate scratch, arm the resampler, install + start the IOProc.
            outL.assign (kMaxIoFrames * 2, 0.f); outR.assign (kMaxIoFrames * 2, 0.f);
            resample = std::fabs (captureRate - engineRate) > 0.5;
            if (resample)
            {
                rs.SetMode (false, 0, true, 64, 32);   // windowed sinc
                rs.SetFeedMode (true);                 // input-driven: the IOProc dictates the input count
                rs.SetRates (captureRate, engineRate);
                rs.Prealloc (2, kMaxIoFrames, kMaxIoFrames * 2);
                rs.Reset();
                rsOut.assign ((size_t) kMaxIoFrames * 2 * 2, 0.0);
            }

            SlowStep stProc ("AudioDeviceCreateIOProcID + AudioDeviceStart");
            if (OSStatus e = AudioDeviceCreateIOProcID (aggID, &Impl::ioProc, this, &procID); e != noErr || procID == nullptr)
                { teardown(); return fail ("AudioDeviceCreateIOProcID", e); }
            if (OSStatus e = AudioDeviceStart (aggID, procID); e != noErr) { teardown(); return fail ("AudioDeviceStart", e); }

            // The start above is where macOS shows its prompt and waits (up to ~90 s) for an answer.
            // Not granted by now: close the tap rather than keep one that macOS keeps asking about.
            if (! audioCapturePermitted())
            {
                teardown();
                permissionMissing.store (true, std::memory_order_relaxed);
                nxdesk::log ("SystemAudioCapture: system-audio permission not granted — capture closed");
                return false;
            }

            nxdesk::log ("SystemAudioCapture: started (" + std::to_string ((int) captureRate) + " Hz, " + std::to_string ((int) channels)
                         + " ch, " + (interleaved ? "interleaved" : "non-interleaved") + " -> " + std::to_string ((int) engineRate)
                         + " Hz" + (resample ? ", sinc resampled" : ", no resampling") + ")");
            active.store (true, std::memory_order_relaxed);
            return true;
        }
    }
};

SystemAudioCapture::SystemAudioCapture (nxhost::Patchbay& pb) : impl_ (std::make_unique<Impl> (pb)), pb_ (pb) {}
SystemAudioCapture::~SystemAudioCapture() { stop(); }
std::string SystemAudioCapture::captureTargetName() { return {}; }   // the tap excludes our own process

bool SystemAudioCapture::platformSupported()
{
    if (@available (macOS 14.2, *)) return true;
    return false;
}

bool SystemAudioCapture::start (double engineRate)
{
    stop();
    if (! platformSupported()) return false;
    return impl_->setup (engineRate);
}

void SystemAudioCapture::stop() { if (impl_) impl_->teardown(); }
bool SystemAudioCapture::running() const { return impl_ && impl_->active.load (std::memory_order_relaxed); }
double SystemAudioCapture::rate() const { return running() ? impl_->engineRate : 0.0; }
bool SystemAudioCapture::permissionMissing() const { return impl_ && impl_->permissionMissing.load (std::memory_order_relaxed); }
