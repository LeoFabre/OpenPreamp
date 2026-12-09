// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#pragma once
// native-preamp/host/AudioCallbackContract.h  (Story 7.1 — Epic 7 desktop JUCE port)
//
// THE HOST-AGNOSTIC AUDIO-CALLBACK SEAM.
//
// `render.cpp` used to be the only place the per-block engine call lived, tangled up
// with Bela's audioRead/audioWrite, ctx->audioFrames, mlockall, rt_printf and the
// AArch64 timer asm. This header extracts the ONE part of that per-block work that owns
// no platform API — draining the param queue and calling `InputCore::process(...)` —
// as a contract both hosts sit on:
//
//   host gathers a block of de-interleaved inputs  ->  processEngineBlock(...)  ->  host scatters the outputs
//
// The host owns everything else: how inputs are gathered (Bela audioRead vs a JUCE
// channel pointer vs silence), how outputs are scattered, the setup lifecycle order,
// sub-blocking to <= kMaxBlock, and the two INJECTABLE PLATFORM HOOKS below. `InputCore`
// and every dsp/ header are UNCHANGED by this seam — it wraps the engine, it does not
// reach inside it (Story 7.1 AC3).
//
// ── The two injectable platform hooks (AC1) ──────────────────────────────────────────
// These are named by the contract but IMPLEMENTED and PLACED by each host, because their
// correct placement is genuinely platform-specific and moving them would change Bela's
// measured, bit-exact behaviour (AC2):
//
//   1. Denormal flush-to-zero. A thread/scope property, NOT per-block work. The Bela host
//      arms FPCR bit 24 ONCE on the audio thread (AArch64 asm, first render call). A
//      desktop host wraps each callback in `juce::ScopedNoDenormals` — which handles BOTH
//      x86 (SSE FZ|DAZ) and Apple-Silicon/ARM (FPCR) correctly, so the contract deliberately
//      does NOT ship its own guard (a hand-rolled SSE-only one would silently no-op on ARM
//      Macs, where denormals still matter). Freeverb's own undenormalise macro is compiled
//      out and RELIES on FTZ being armed — a reverb tail generates denormals otherwise and
//      tanks the audio thread.
//   2. RT logging / instrumentation. Bela logs underrun edges + a running WCET via `rt_printf`
//      off `ctx->underrunCount` (a Bela-only field). A desktop host has no such counter and
//      logs nothing in 7.1. So logging stays entirely host-side; the contract does not route
//      it through a per-block indirection (that would add an indirect call to the Bela hot
//      loop and break AC2's bit-for-bit requirement).
//
// This header includes ONLY InputCore.h (header-only, no platform API). It must never gain
// a <Bela.h>, <juce_*>, socket, /dev/shm or OS include — that is the whole point of the seam.

#include "InputCore.h"   // InputCore + InputCore::kMaxBlock — header-only DSP, no platform API
#include <cassert>       // debug-only contract checks; compiled out under NDEBUG (RT-safe in release)

namespace nxhost {

// Block-size ceiling for a single processEngineBlock() call. Mirrors the engine's hard
// limit: every internal InputCore buffer is a fixed [kMaxBlock] stack array and
// process() asserts frames <= kMaxBlock. A host feeding a larger device buffer MUST
// sub-block into <= kMaxBlock chunks (desktop) or clamp (Bela runs -p16, far below it).
static constexpr unsigned kMaxBlock = InputCore::kMaxBlock;   // == 128

// The de-interleaved ENGINE INPUTS for one block. Each pointer addresses at least
// `frames` floats. The host gathers these from its platform source (Bela audioRead, a
// JUCE input channel, or a shared silence buffer for anything unpatched). A/B are stereo,
// C/D are mono. FX A/B returns are the external hardware stereo returns (IN 6/7, 8/9);
// feed silence when nothing is patched (an unpatched FX loop then contributes nothing,
// exactly as on the box).
struct EngineInputs {
    const float* aL      = nullptr;  const float* aR      = nullptr;   // Input A stereo
    const float* bL      = nullptr;  const float* bR      = nullptr;   // Input B stereo
    const float* c       = nullptr;  const float* d       = nullptr;   // Input C / D  (mono)
    const float* fxARetL = nullptr;  const float* fxARetR = nullptr;   // FX A stereo return
    const float* fxBRetL = nullptr;  const float* fxBRetR = nullptr;   // FX B stereo return
};

// The ENGINE OUTPUTS for one block. `busL/busR` is the mandatory internal BUS sink
// (InputCore's `out[0]/out[1]` — post MasterEq / MasterLimiter). The rest are the
// null-able output/send stages: passing a null PAIR skips that stage entirely (see the
// InputCore::process contract). The host provides real buffers for the stages it will
// route to hardware and leaves the others null (or points them at throwaway scratch).
// Both members of a pair must be non-null together, or both null.
struct EngineOutputs {
    float* busL       = nullptr;  float* busR       = nullptr;   // out[0]/out[1] — internal bus (REQUIRED)
    float* fxASendL   = nullptr;  float* fxASendR   = nullptr;   // FX A send (null-able pair)
    float* fxBSendL   = nullptr;  float* fxBSendR   = nullptr;   // FX B send (null-able pair)
    float* masterOutL = nullptr;  float* masterOutR = nullptr;   // master output stage (null-able pair)
    float* boothOutL  = nullptr;  float* boothOutR  = nullptr;   // booth output stage (null-able pair)
};

// THE SEAM. The one host-agnostic per-block step: drain queued params (inside process)
// and run the engine, mapping the contract's buffer set onto InputCore's 20-arg entry
// point. Everything platform-specific (gather, scatter, denormal arm, logging, timing)
// lives in the host on either side of this call.
//
// `frames` MUST be <= kMaxBlock — the host guarantees this by sub-blocking or clamping.
// This is a thin inline forwarding to the identical call render.cpp made before the
// refactor, so the compiler emits the same code (Story 7.1 Task 2: proven, not assumed).
inline void processEngineBlock(InputCore& core,
                               const EngineInputs& in,
                               const EngineOutputs& out,
                               unsigned frames) noexcept
{
    // Enforce the buffer-set invariants documented above. These are debug-only (assert
    // compiles to nothing under NDEBUG, so the release/RT hot loop is unchanged), but they
    // turn a silent nullptr deref inside process() into an immediate, located failure — which
    // matters now that 7.3's runtime patchbay will populate these structs dynamically.
    assert(frames <= kMaxBlock          && "processEngineBlock: frames must be <= kMaxBlock");
    assert(in.aL && in.aR               && "Input A is a required non-null pair");
    assert(in.bL && in.bR               && "Input B is a required non-null pair");
    assert(in.c  && in.d                && "Input C/D are required non-null");
    assert(in.fxARetL && in.fxARetR     && "FX A return is a required non-null pair");
    assert(in.fxBRetL && in.fxBRetR     && "FX B return is a required non-null pair");
    assert(out.busL && out.busR         && "the internal bus is a REQUIRED non-null pair");
    // Output/send stages are null-able, but each must be null as a PAIR (both or neither).
    assert((!!out.fxASendL   == !!out.fxASendR)   && "FX A send: null both or non-null both");
    assert((!!out.fxBSendL   == !!out.fxBSendR)   && "FX B send: null both or non-null both");
    assert((!!out.masterOutL == !!out.masterOutR) && "master out: null both or non-null both");
    assert((!!out.boothOutL  == !!out.boothOutR)  && "booth out: null both or non-null both");

    float* bus[2] = { out.busL, out.busR };   // == render.cpp's `float* out[2] = { l, r };`
    core.process(in.aL, in.aR, in.bL, in.bR, in.c, in.d, bus,
                 in.fxARetL, in.fxARetR, in.fxBRetL, in.fxBRetR,
                 out.fxASendL, out.fxASendR, out.fxBSendL, out.fxBSendR,
                 out.masterOutL, out.masterOutR, out.boothOutL, out.boothOutR,
                 frames);
}

} // namespace nxhost
