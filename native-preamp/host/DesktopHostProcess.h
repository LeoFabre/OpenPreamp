// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#pragma once
// native-preamp/host/DesktopHostProcess.h — Epic 7 desktop JUCE port (audio verification harness).
//
// THE DESKTOP PER-CALLBACK HOST STEP, extracted so it is DRIVEABLE BY A TEST.
//
// The desktop host's per-block work — sub-blocking the device buffer to <= kMaxBlock, gather() ->
// processEngineBlock() -> scatter(), the mono-output fold, and clearing device channels the map does
// not drive — used to live INSIDE MainComponent::getNextAudioBlock(). That made it uncompilable by any
// native_* harness (the reason the 7.3 loopback splice bug went uncaught until code review). This
// header lifts that loop out, byte-for-byte, as a platform-free function both the JUCE callback and
// tools/regression/native_desktop_render_test.cpp call. So the desktop audio path — real engine, real
// patchbay, real loopback — can be exercised offline (no JUCE, no audio device, no manual listen).
//
// PLATFORM-FREE: includes only the seam + Patchbay. It must never gain a <juce_*>, <Bela.h>, socket
// or OS include — same discipline as AudioCallbackContract.h. render.cpp (Bela) does NOT use this: it
// keeps its compile-time Config.h gather/scatter and stays bit-exact (7.1 AC2/AC3).

#include "AudioCallbackContract.h"   // InputCore, EngineInputs/Outputs, kMaxBlock, processEngineBlock
#include "Patchbay.h"                // nxhost::Patchbay (runtime routing + internal loopback)
#include <algorithm>                 // std::min

namespace nxhost {

// Device-channel ceiling: THE single source of truth shared by the desktop selector's in/out limit,
// the per-block fixed-size device-pointer arrays here, and patchbay.json channel-index validation. A
// device (or a JSON `ch`) beyond this is uniformly, knowably out of range. (Was MainComponent::kMaxDevCh;
// moved here so the seam that actually indexes the arrays owns the bound.)
static constexpr int kMaxDevCh = 32;

// Process ONE device buffer through the patchbay + engine, exactly as the desktop audio callback does.
//
//   devChans[c] : channel c of a duplex device buffer — read as input AND written as output, in place,
//                 addressing >= numFrames floats. Matches juce::AudioBuffer (in==out share memory).
//   nCh         : channels present in devChans (<= kMaxDevCh; the desktop selector guarantees this).
//   numFrames   : frames in this callback (any size; sub-blocked to <= kMaxBlock internally).
//   numInputs / numOutputs : the device's ACTUAL active in/out counts (clamped to nCh and kMaxDevCh).
//
// gather reads the inputs BEFORE processEngineBlock, scatter writes the outputs AFTER, so the in-place
// duplex use is free of aliasing hazards (the engine writes only its own scratch). RT-safe: fixed-size
// stack arrays, no alloc/lock/syscall.
inline void processDeviceBuffer(InputCore& core, Patchbay& pb,
                                float* const* devChans, int nCh, int numFrames,
                                int numInputs, int numOutputs) noexcept
{
    // Clamp our real in/out counts to what the buffer holds and to the fixed ceiling (defensive; keeps
    // the per-block pointer arrays fixed-size stack). Mirrors getNextAudioBlock's jmin chain.
    const int nIn  = std::min(std::min(numInputs,  nCh), kMaxDevCh);
    const int nOut = std::min(std::min(numOutputs, nCh), kMaxDevCh);

    // Sub-block the device buffer into <= kMaxBlock (128) chunks and route each through the patchbay
    // (7.3 AC6). A clamp would silently drop the tail of a 256/441/480/512 buffer.
    for (int off = 0; off < numFrames; off += static_cast<int>(kMaxBlock))
    {
        const int F = std::min(static_cast<int>(kMaxBlock), numFrames - off);

        // Per-channel device pointers for this sub-block (offset into the shared duplex buffer).
        const float* devIn[kMaxDevCh];
        float*       devOut[kMaxDevCh];
        for (int c = 0; c < nIn;  ++c) devIn[c]  = devChans[c] + off;
        for (int c = 0; c < nOut; ++c) devOut[c] = devChans[c] + off;

        EngineInputs  eIn;
        EngineOutputs eOut;
        pb.gather(eIn, devIn, nIn, static_cast<unsigned>(F));
        pb.prepareOutputs(eOut);
        processEngineBlock(core, eIn, eOut, static_cast<unsigned>(F));

        if (nOut == 1)
        {
            // Mono-output device: the map sends master L→0, R→1, so a single physical channel would
            // drop the right side. Scatter a 2-wide scratch and fold 0.5*(L+R) onto the one channel
            // (restores the 7.1 downmix instead of silently losing R).
            float m0[kMaxBlock], m1[kMaxBlock];
            float* mono[2] = { m0, m1 };
            pb.scatter(eOut, mono, 2, static_cast<unsigned>(F));
            float* w = devOut[0];
            for (int n = 0; n < F; ++n) w[n] = 0.5f * (m0[n] + m1[n]);
        }
        else
        {
            pb.scatter(eOut, devOut, nOut, static_cast<unsigned>(F));
        }

        // Buffer channels beyond the device's real outputs (input-only slots on an in>out device) are
        // not ours to write; scatter already zeroed [0,nOut). Clear the rest so nothing stale leaks.
        for (int c = nOut; c < nCh; ++c)
            for (int n = 0; n < F; ++n) devChans[c][off + n] = 0.0f;
    }
}

} // namespace nxhost
