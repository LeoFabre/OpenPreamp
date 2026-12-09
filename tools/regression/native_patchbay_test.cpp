// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// native_patchbay_test.cpp — Story 7.3 (Epic 7 desktop JUCE port), Tasks 1/2/5.
//
// Proves the RUNTIME channel map (native-preamp/host/ChannelMap.h) + the host-side routing
// (native-preamp/host/Patchbay.h) behave correctly, WITHOUT the real engine — a small stub
// "engine" moves inputs to outputs so we can trace exactly where the patchbay routes each port.
// This is the host-level routing test the 1.4 review asked for: the channel map used to be
// exercised only in render.cpp (which no native_* harness compiles), so a map transposition
// passed the whole suite green. 7.3 makes the map runtime, so it MUST be caught here.
//
// Jobs:
//   0. SSOT — belaDefault() reproduces Config.h's cfg::k* EXACTLY (asserted against the real
//      constants, so an unmirrored Config.h edit is caught, not silently shipped).
//   1. belaDefault parity — the default map routes every engine port to/from the SAME device
//      channel Config.h hard-codes, i.e. it reproduces the fixed map exactly.
//   2. internal loopback — desktopStereoDefault loops FX sends back to FX returns with EXACTLY
//      one block (kMaxBlock) of latency (Story 7.3 D1), so a 2-in/2-out card hears the FX loop.
//   3. clean silence + null-pair — unmapped inputs are silence (non-null), unmapped device
//      outputs are zero (not stale), and a None output stage stays a null pair (skipped).
//   4. no-splice — the loopback ring is sample-continuous, so the FX return is the send delayed
//      by exactly one block even on a non-128-multiple device buffer (e.g. 480 frames).
//
// Compile & run (from repo root):
//   c++ -std=c++17 -I native-preamp -I native-preamp/dsp/freeverb -I native-preamp/dsp/sampletower \
//       native-preamp/dsp/freeverb/revmodel.cpp native-preamp/dsp/freeverb/comb.cpp \
//       native-preamp/dsp/freeverb/allpass.cpp native-preamp/dsp/sampletower/AudioFile.cpp \
//       tools/regression/native_patchbay_test.cpp -o /tmp/patchbay && /tmp/patchbay

#include "host/ChannelMap.h"          // via -I native-preamp
#include "host/Patchbay.h"
#include "Config.h"                   // cfg::k* — belaDefault() must reproduce these EXACTLY
#include <cstdio>
#include <algorithm>
#include <cmath>
#include <vector>

using namespace nxhost;

namespace {

int g_fails = 0;
void check(bool ok, const char* msg) {
    std::printf("  %s %s\n", ok ? "PASS" : "FAIL", msg);
    if (!ok) ++g_fails;
}

// A stub engine: a pure pointer-mover that lets the test trace routing. It writes, into each
// (active) output stage, a KNOWN function of the inputs:
//   masterOut = Input A        boothOut = Input B
//   fxASend   = FX A return    fxBSend  = FX B return
// so "what device channel does FX A send land on" and "does the FX return carry last block's
// send" are both directly observable. Skips any stage whose pointers are null (contract).
void stubEngine(const EngineInputs& in, const EngineOutputs& out, unsigned F) {
    auto cp = [&](float* dst, const float* src) { if (dst && src) for (unsigned n = 0; n < F; ++n) dst[n] = src[n]; };
    cp(out.masterOutL, in.aL);      cp(out.masterOutR, in.aR);
    cp(out.boothOutL,  in.bL);      cp(out.boothOutR,  in.bR);
    cp(out.fxASendL,   in.fxARetL); cp(out.fxASendR,   in.fxARetR);
    cp(out.fxBSendL,   in.fxBRetL); cp(out.fxBSendR,   in.fxBRetR);
    // bus is required non-null but discarded by the host; leave it (engine would write it).
}

// Drive one block through the patchbay + stub engine.
void runBlock(Patchbay& pb, const float* const* devIn, int nIn,
              float* const* devOut, int nOut, unsigned F) {
    EngineInputs in;
    pb.gather(in, devIn, nIn, F);
    EngineOutputs out;
    pb.prepareOutputs(out);
    stubEngine(in, out, F);
    pb.scatter(out, devOut, nOut, F);
}

} // namespace

int main() {
    // F == kMaxBlock so "one block of latency" in the loopback test means exactly one full block:
    // the loopback is now a FIXED kMaxBlock-sample delay (sample-continuous ring), independent of
    // sub-block size — see test 4 for the mixed-size (non-128-multiple) proof.
    constexpr unsigned F = kMaxBlock;

    // ── 0. belaDefault() reproduces Config.h EXACTLY (SSOT guard). ─────────────────────────────
    // ChannelMap.h hardcodes the device channels; this ties them back to cfg::k* so a Config.h
    // edit that is NOT mirrored into belaDefault() fails here (the 1.4 "no harness reads the real
    // channel map" gap, now closed for the fixed map too — render.cpp still consumes cfg::k*).
    {
        const ChannelMap m = ChannelMap::belaDefault();
        auto inEq  = [&](InPort p, unsigned ch)  { return m.in[p].kind == SrcKind::Device  && m.in[p].deviceCh  == ch; };
        auto outEq = [&](OutPort p, unsigned ch) { return m.out[p].kind == DstKind::Device && m.out[p].deviceCh == ch; };
        const bool ins = inEq(IN_A_L, cfg::kInA[0]) && inEq(IN_A_R, cfg::kInA[1])
                      && inEq(IN_B_L, cfg::kInB[0]) && inEq(IN_B_R, cfg::kInB[1])
                      && inEq(IN_C,   cfg::kInC)    && inEq(IN_D,   cfg::kInD)
                      && inEq(IN_FXA_RET_L, cfg::kFxaReturnIn[0]) && inEq(IN_FXA_RET_R, cfg::kFxaReturnIn[1])
                      && inEq(IN_FXB_RET_L, cfg::kFxbReturnIn[0]) && inEq(IN_FXB_RET_R, cfg::kFxbReturnIn[1]);
        const bool outs = outEq(OUT_MASTER_L, cfg::kOutL) && outEq(OUT_MASTER_R, cfg::kOutR)
                       && outEq(OUT_BOOTH_L,  cfg::kBoothOut[0]) && outEq(OUT_BOOTH_R, cfg::kBoothOut[1])
                       && outEq(OUT_FXA_SEND_L, cfg::kFxaSendOut[0]) && outEq(OUT_FXA_SEND_R, cfg::kFxaSendOut[1])
                       && outEq(OUT_FXB_SEND_L, cfg::kFxbSendMono)   && outEq(OUT_FXB_SEND_R, cfg::kFxbSendMono);
        check(ins,  "SSOT: belaDefault() inputs match cfg::k* (Config.h) exactly");
        check(outs, "SSOT: belaDefault() outputs match cfg::k* (Config.h) exactly");
    }

    // ── 1. belaDefault parity: 10-in/10-out, each device-in channel a distinct constant. ──────
    {
        Patchbay pb; pb.setMap(ChannelMap::belaDefault()); pb.resetLoopback();
        std::vector<std::vector<float>> in(10, std::vector<float>(F));
        std::vector<std::vector<float>> outbuf(10, std::vector<float>(F, -999.f));
        for (int c = 0; c < 10; ++c) for (unsigned n = 0; n < F; ++n) in[c][n] = 100.f + c;  // ch c -> value 100+c
        const float* dIn[10]; float* dOut[10];
        for (int c = 0; c < 10; ++c) { dIn[c] = in[c].data(); dOut[c] = outbuf[c].data(); }

        runBlock(pb, dIn, 10, dOut, 10, F);

        // With belaDefault + the stub (8-in/8-out map, 2026-11-10): master(=A, IN 2/3) -> OUT 4/5;
        // booth(=B, IN 4/5) -> OUT 2/3; fxA send(=fxA ret, mono IN 8 on both sides) -> OUT 6/7;
        // fxB send(=fxB ret, mono IN 9 on both sides) -> both ports SUM on OUT 8 (the Bela host
        // halves it, a Patchbay cannot). OUT 0/1 (master mirror: render.cpp only) and OUT 9 (sub)
        // are not driven by the map -> zero.
        auto val = [&](int c) { return outbuf[c][0]; };
        check(val(4) == 102.f && val(5) == 103.f, "belaDefault: master OUT 4/5 <- Input A (IN 2/3)");
        check(val(2) == 104.f && val(3) == 105.f, "belaDefault: booth OUT 2/3 <- Input B (IN 4/5)");
        check(val(6) == 108.f && val(7) == 108.f, "belaDefault: FX A send OUT 6/7 <- mono FX A return (IN 8)");
        check(val(8) == 218.f,                    "belaDefault: FX B send L+R summed on OUT 8 <- mono FX B return (IN 9)");
        check(val(0) == 0.f && val(1) == 0.f && val(9) == 0.f, "belaDefault: OUT 0/1 and sub OUT 9 cleanly zeroed");
    }

    // ── 2. Internal loopback, exactly one block of latency (desktopStereoDefault, 2-in/2-out). ─
    {
        Patchbay pb; pb.setMap(ChannelMap::desktopStereoDefault()); pb.resetLoopback();
        std::vector<std::vector<float>> in(2, std::vector<float>(F));
        std::vector<std::vector<float>> outbuf(2, std::vector<float>(F));
        const float* dIn[2]; float* dOut[2];
        for (int c = 0; c < 2; ++c) { dIn[c] = in[c].data(); dOut[c] = outbuf[c].data(); }

        // The stub sets fxASend = fxARet. desktopStereoDefault loops fxASend -> fxARet. So the
        // return is silent until a send exists. To seed a send, we temporarily route Input A into
        // the FX A send path via the stub? No — keep it clean: the stub's fxASend = fxARet, and
        // fxARet = last block's fxASend (loopback). With no external injection the loop stays 0.
        // Instead, verify the loopback plumbing directly by INJECTING a known send: gather, then
        // overwrite the send scratch through a custom step.
        //
        // Simpler + honest: verify the DELAY. Block k: set device IN 0/1 = k. A modified stub
        // writes fxASend = Input A (so the send carries the input). Loopback feeds it to fxARet
        // next block. We read the gathered fxARet each block and assert it equals the PREVIOUS
        // block's Input A (one-block latency), and block 0's fxARet is silence.
        float prevA = 0.f;
        for (int k = 0; k < 4; ++k) {
            const float a = 10.f * (k + 1);
            for (unsigned n = 0; n < F; ++n) { in[0][n] = a; in[1][n] = a; }

            EngineInputs ein; pb.gather(ein, dIn, 2, F);
            // Observe the FX A return the patchbay handed us this block:
            const float gotRet = ein.fxARetL[0];
            check(std::fabs(gotRet - prevA) < 1e-6f,
                  k == 0 ? "loopback: block 0 FX A return is silence (no stale)"
                         : "loopback: FX A return carries PREVIOUS block's send (1-block latency)");

            EngineOutputs out; pb.prepareOutputs(out);
            // stub: fxASend = Input A  (seed the loop with this block's input)
            for (unsigned n = 0; n < F; ++n) { out.fxASendL[n] = ein.aL[n]; out.fxASendR[n] = ein.aR[n]; }
            // master = Input A too, just so master out is exercised
            for (unsigned n = 0; n < F; ++n) { out.masterOutL[n] = ein.aL[n]; out.masterOutR[n] = ein.aR[n]; }
            pb.scatter(out, dOut, 2, F);
            prevA = a;
        }
        // fxASend routes to LOOP_A, not to a device channel -> master (device 0/1) carries A,
        // and the send never reaches a physical out on a 2-out card.
        check(std::fabs(outbuf[0][0] - 40.f) < 1e-6f, "loopback: master still reaches device OUT 0 (last block A=40)");
    }

    // ── 3. Clean silence + null-pair (desktopStereoDefault). ──────────────────────────────────
    {
        Patchbay pb; pb.setMap(ChannelMap::desktopStereoDefault()); pb.resetLoopback();
        std::vector<std::vector<float>> in(2, std::vector<float>(F, 7.f));
        std::vector<std::vector<float>> outbuf(4, std::vector<float>(F, -999.f));  // pretend a 4-out card
        const float* dIn[2]; float* dOut[4];
        for (int c = 0; c < 2; ++c) dIn[c] = in[c].data();
        for (int c = 0; c < 4; ++c) dOut[c] = outbuf[c].data();

        EngineInputs ein; pb.gather(ein, dIn, 2, F);
        // Unmapped inputs (B/C/D) must be non-null AND silent.
        check(ein.bL && ein.bR && ein.c && ein.d, "silence: unmapped inputs are non-null (silence buffer, never nullptr)");
        check(ein.bL[0] == 0.f && ein.c[0] == 0.f && ein.d[0] == 0.f, "silence: unmapped inputs read 0");
        // Input A IS mapped -> non-null, carries the device signal.
        check(ein.aL[0] == 7.f, "silence: mapped Input A carries the device signal");

        EngineOutputs out; pb.prepareOutputs(out);
        // Booth is None in desktopStereoDefault -> null PAIR (stage skipped); master is active.
        check(out.boothOutL == nullptr && out.boothOutR == nullptr, "null-pair: booth stage is a null pair (skipped)");
        check(out.masterOutL != nullptr && out.masterOutR != nullptr, "null-pair: master stage is a non-null pair");
        check(out.busL != nullptr && out.busR != nullptr, "null-pair: internal bus is always non-null (required)");

        stubEngine(ein, out, F);
        pb.scatter(out, dOut, 4, F);
        // master -> OUT 0/1; OUT 2/3 undriven on this 4-out card -> must be ZERO, not stale -999.
        check(outbuf[2][0] == 0.f && outbuf[3][0] == 0.f, "silence: undriven device outputs zeroed (not stale)");
    }

    // ── 4. No splice on a non-128-multiple device buffer (480 = 128+128+128+96 sub-blocks). ─────
    // The loopback ring must be sample-continuous: the FX return must be the FX send delayed by
    // EXACTLY kMaxBlock samples across the whole stream, regardless of how the device buffer is
    // sub-blocked. The pre-fix single-buffer implementation spliced mismatched sub-block offsets on
    // any buffer whose size was not a multiple of 128 → a periodic click. This is that regression test.
    {
        Patchbay pb; pb.setMap(ChannelMap::desktopStereoDefault()); pb.resetLoopback();
        std::vector<std::vector<float>> din(2, std::vector<float>(kMaxBlock, 0.f));
        std::vector<std::vector<float>> dout(2, std::vector<float>(kMaxBlock, 0.f));
        const float* dIn[2]  = { din[0].data(), din[1].data() };
        float*       dOut[2] = { dout[0].data(), dout[1].data() };

        const unsigned subs[4] = { 128, 128, 128, 96 };   // one 480-frame device callback
        std::vector<float> sent, got;                       // absolute-indexed send + return streams
        long t = 0;
        for (int cb = 0; cb < 6; ++cb)
            for (int s = 0; s < 4; ++s) {
                const unsigned F2 = subs[s];
                EngineInputs ein; pb.gather(ein, dIn, 2, F2);
                for (unsigned n = 0; n < F2; ++n) got.push_back(ein.fxARetL[n]);   // return the host sees
                EngineOutputs out; pb.prepareOutputs(out);
                for (unsigned n = 0; n < F2; ++n) {
                    const float v = (float)(t + (long)n + 1);   // ramp; +1 so "0" only ever means silence
                    out.fxASendL[n] = v; out.fxASendR[n] = v;   // inject a known send into the loop
                    sent.push_back(v);
                }
                pb.scatter(out, dOut, 2, F2);
                t += F2;
            }
        bool clean = true;
        for (size_t i = 0; i < got.size(); ++i) {
            const float expect = (i < kMaxBlock) ? 0.f : sent[i - kMaxBlock];   // exact 1-block delay
            if (std::fabs(got[i] - expect) > 1e-6f) { clean = false; break; }
        }
        check(clean, "no-splice: FX return = send delayed exactly one block on a 480-frame buffer");
    }

    // ── 5. System-audio loopback source (Story 7.8): captured audio reaches Input A. ────────────
    // A SrcKind::SystemLoopback port reads the Patchbay's cross-thread capture ring (fed by
    // pushSystemAudio), NOT a device channel. Proves: captured frames reach Input A; underrun
    // (capture lagging) → silence not stale; a partial fill → captured frames then a silent tail.
    {
        Patchbay pb;
        ChannelMap m = ChannelMap::desktopStereoDefault();
        m.in[IN_A_L] = InRoute{ SrcKind::SystemLoopback, 0, LOOP_NONE };
        m.in[IN_A_R] = InRoute{ SrcKind::SystemLoopback, 0, LOOP_NONE };
        pb.setMap(m); pb.resetLoopback(); pb.resetSystemAudio();

        std::vector<float> capL(F), capR(F);
        for (unsigned n = 0; n < F; ++n) { capL[n] = 1.f + n; capR[n] = 1000.f + n; }
        pb.pushSystemAudio(capL.data(), capR.data(), F);

        // Device inputs present but IRRELEVANT — Input A must come from the ring, not the device.
        std::vector<std::vector<float>> din(2, std::vector<float>(F, -5.f));
        const float* dIn[2] = { din[0].data(), din[1].data() };
        EngineInputs ein; pb.gather(ein, dIn, 2, F);
        bool okLR = true;
        for (unsigned n = 0; n < F; ++n)
            if (ein.aL[n] != 1.f + (float)n || ein.aR[n] != 1000.f + (float)n) okLR = false;
        check(okLR, "sysloop: Input A L/R carry the captured system audio (not the device input)");

        // Underrun: nothing pushed this block → silence-filled, never stale, no crash.
        EngineInputs ein2; pb.gather(ein2, dIn, 2, F);
        bool silent = true;
        for (unsigned n = 0; n < F; ++n) if (ein2.aL[n] != 0.f || ein2.aR[n] != 0.f) silent = false;
        check(silent, "sysloop: underrun (capture lagging) -> Input A silence, not stale");

        // Partial fill: push F/2, drain F → first half captured, tail silent.
        pb.resetSystemAudio();
        pb.pushSystemAudio(capL.data(), capR.data(), F / 2);
        EngineInputs ein3; pb.gather(ein3, dIn, 2, F);
        bool partial = true;
        for (unsigned n = 0; n < F / 2; ++n)  if (ein3.aL[n] != 1.f + (float)n) partial = false;
        for (unsigned n = F / 2; n < F; ++n)  if (ein3.aL[n] != 0.f)            partial = false;
        check(partial, "sysloop: partial fill -> captured frames then silence tail");
    }

    // ── 6. System-audio source INACTIVE: ring is not drained, other sources unaffected. ─────────
    {
        Patchbay pb; pb.setMap(ChannelMap::desktopStereoDefault()); pb.resetLoopback(); pb.resetSystemAudio();
        std::vector<float> capL(F, 42.f), capR(F, 43.f);
        pb.pushSystemAudio(capL.data(), capR.data(), F);   // pushed, but NO port routes SystemLoopback
        std::vector<std::vector<float>> din(2, std::vector<float>(F, 7.f));
        const float* dIn[2] = { din[0].data(), din[1].data() };
        EngineInputs ein; pb.gather(ein, dIn, 2, F);
        check(ein.aL[0] == 7.f, "sysloop: inactive source -> Input A still from device, ring untouched");
    }

    // ── 7. LIVE RE-PATCH (Story 7.6 Task 1). ────────────────────────────────────────────────────
    // Until 7.6 the map was only ever swapped with audio STOPPED (setMap() from prepareToPlay), so a
    // bare `map_ = m` copy was safe. The routing UI swaps it from a control thread while the audio
    // thread is mid-callback, which is a data race on the map AND — because gather(), prepareOutputs()
    // and scatter() each read the map independently — a swap landing between them would SPLIT one
    // block across two different maps. Both properties are asserted here deterministically, no
    // threads needed: a swap issued between gather() and scatter() is exactly the interleaving a real
    // race would produce, made reproducible.
    {
        const unsigned Fr = kMaxBlock;
        Patchbay pb;

        // Map A: Input A <- dev 0/1, master -> dev 0/1.  Map B: the same ports on dev 2/3.
        ChannelMap A = ChannelMap::desktopStereoDefault();
        ChannelMap B = A;
        B.in [IN_A_L]        = InRoute { SrcKind::Device, 2, LOOP_NONE };
        B.in [IN_A_R]        = InRoute { SrcKind::Device, 3, LOOP_NONE };
        B.out[OUT_MASTER_L]  = OutRoute{ DstKind::Device, 2, LOOP_NONE };
        B.out[OUT_MASTER_R]  = OutRoute{ DstKind::Device, 3, LOOP_NONE };

        pb.setMap(A);
        pb.resetLoopback();

        std::vector<std::vector<float>> din(4, std::vector<float>(Fr, 0.f));
        for (unsigned n = 0; n < Fr; ++n) {
            din[0][n] = 10.f; din[1][n] = 11.f;      // what map A listens to
            din[2][n] = 20.f; din[3][n] = 21.f;      // what map B listens to
        }
        std::vector<std::vector<float>> dout(4, std::vector<float>(Fr, -1.f));
        const float* dIn[4]  = { din[0].data(),  din[1].data(),  din[2].data(),  din[3].data()  };
        float*       dOut[4] = { dout[0].data(), dout[1].data(), dout[2].data(), dout[3].data() };

        // One block, with a re-patch landing in the middle of it.
        EngineInputs  ein;  pb.gather(ein, dIn, 4, Fr);
        pb.setMap(B);                                 // control thread re-patches mid-block
        EngineOutputs eout; pb.prepareOutputs(eout);
        stubEngine(ein, eout, Fr);
        pb.scatter(eout, dOut, 4, Fr);

        check(dout[0][0] == 10.f && dout[1][0] == 11.f,
              "re-patch: a swap mid-block does not split the block (the whole block uses the map gather() pinned)");
        check(dout[2][0] == 0.f && dout[3][0] == 0.f,
              "re-patch: the incoming map's channels stay untouched until the next block");

        // The swap takes effect at the next block boundary, not later and not never.
        for (auto& v : dout) std::fill(v.begin(), v.end(), -1.f);
        runBlock(pb, dIn, 4, dOut, 4, Fr);
        check(dout[2][0] == 20.f && dout[3][0] == 21.f,
              "re-patch: the NEXT block follows the new map (Input A <- dev 2/3 -> master 2/3)");
        check(dout[0][0] == 0.f && dout[1][0] == 0.f,
              "re-patch: the old map's channels are released, cleanly silent rather than stale");
    }

    // ── 8. Re-patch resets the loopback ring (Story 7.6 Task 1). ────────────────────────────────
    // A bus that stops being driven must not keep replaying the last samples that were written into
    // its ring. Without a reset on swap, the FX return reads a frozen block forever.
    {
        const unsigned Fr = kMaxBlock;
        Patchbay pb;
        ChannelMap withLoop = ChannelMap::desktopStereoDefault();   // FX A send -> loop A, ret <- loop A
        pb.setMap(withLoop);
        pb.resetLoopback();

        std::vector<std::vector<float>> din(4, std::vector<float>(Fr, 0.f));
        std::vector<std::vector<float>> dout(4, std::vector<float>(Fr, 0.f));
        const float* dIn[4]  = { din[0].data(),  din[1].data(),  din[2].data(),  din[3].data()  };
        float*       dOut[4] = { dout[0].data(), dout[1].data(), dout[2].data(), dout[3].data() };

        // Prime loop bus A with a known non-zero payload by scattering a filled FX A send.
        EngineOutputs prime; pb.prepareOutputs(prime);
        for (unsigned n = 0; n < Fr; ++n) { prime.fxASendL[n] = 5.f; prime.fxASendR[n] = 6.f; }
        pb.scatter(prime, dOut, 4, Fr);

        // Re-patch to a map where NOTHING drives loop bus A any more.
        ChannelMap noLoop = withLoop;
        noLoop.out[OUT_FXA_SEND_L] = OutRoute{ DstKind::None, 0, LOOP_NONE };
        noLoop.out[OUT_FXA_SEND_R] = OutRoute{ DstKind::None, 0, LOOP_NONE };
        pb.setMap(noLoop);

        EngineInputs after; pb.gather(after, dIn, 4, Fr);
        check(after.fxARetL[0] == 0.f && after.fxARetR[0] == 0.f,
              "re-patch: the loopback ring is reset on swap, so an undriven bus does not replay frozen samples");
    }

    // ── 9. Half-routed stage transitions + the internal FX loop stays bounded (Story 7.6 Task 5). ─
    // `deferred-work.md` (7.3 re-review, item d) lists both of these as untested, and 7.6 is what makes
    // them reachable: before this story the map only ever changed with audio stopped, so a stage could
    // not transition at all. Now the routing UI can half-route a stage between two blocks.
    {
        Patchbay pb;
        pb.setMap(ChannelMap::desktopStereoDefault());
        pb.resetLoopback();
        const unsigned F = 64;
        std::vector<std::vector<float>> din(4, std::vector<float>(F, 0.f));
        std::vector<std::vector<float>> dout(4, std::vector<float>(F, 0.f));
        const float* dIn[4]  = { din[0].data(),  din[1].data(),  din[2].data(),  din[3].data()  };
        float*       dOut[4] = { dout[0].data(), dout[1].data(), dout[2].data(), dout[3].data() };

        // Both master ports routed: the stage is active and Input A reaches device 0/1.
        for (unsigned n = 0; n < F; ++n) { din[0][n] = 0.25f; din[1][n] = -0.5f; }
        runBlock(pb, dIn, 4, dOut, 4, F);
        check(dout[0][0] == 0.25f && dout[1][0] == -0.5f,
              "half-route: both ports routed => the master stage is active");

        // Half-route it LIVE: drop the RIGHT port only. The null-pair rule means the WHOLE stage is
        // skipped, so the left channel must go silent too — and it must be ZEROED, not left holding
        // last block's audio, which is the difference between "muted" and "a stuck tone".
        ChannelMap half = ChannelMap::desktopStereoDefault();
        half.out[OUT_MASTER_R] = OutRoute{ DstKind::None, 0, LOOP_NONE };
        pb.setMap(half);
        runBlock(pb, dIn, 4, dOut, 4, F);
        bool silent = true;
        for (unsigned n = 0; n < F; ++n)
            if (dout[0][n] != 0.f || dout[1][n] != 0.f) silent = false;
        check(silent, "half-route: dropping ONE port silences the whole stage (null-pair), zeroed not stale");

        // Restore both: the stage must come back cleanly on the next block, at full level.
        pb.setMap(ChannelMap::desktopStereoDefault());
        runBlock(pb, dIn, 4, dOut, 4, F);
        check(dout[0][0] == 0.25f && dout[1][0] == -0.5f,
              "half-route: restoring the pair re-activates the stage on the next block");

        // The internal FX loop must stay BOUNDED across a long run. The stub engine copies the FX
        // return straight back into the FX send, so bus A is a literal unity-gain loop — the worst
        // case, and exactly the topology the routing UI now lets an operator create. Bounded means
        // bounded: no growth, no NaN, no denormal drift.
        Patchbay lp;
        lp.setMap(ChannelMap::desktopStereoDefault());
        lp.resetLoopback();
        std::vector<std::vector<float>> ld(4, std::vector<float>(F, 0.f));
        const float* lIn[4]  = { ld[0].data(), ld[1].data(), ld[2].data(), ld[3].data() };
        std::vector<std::vector<float>> lo(4, std::vector<float>(F, 0.f));
        float* lOut[4] = { lo[0].data(), lo[1].data(), lo[2].data(), lo[3].data() };

        // Inject ONE block of signal into the loop, then run silent for a long time.
        {
            EngineOutputs prime; lp.prepareOutputs(prime);
            for (unsigned n = 0; n < F; ++n) { prime.fxASendL[n] = 1.f; prime.fxASendR[n] = -1.f; }
            lp.scatter(prime, lOut, 4, F);
        }
        float peak = 0.f;
        bool finite = true;
        for (int blk = 0; blk < 4000; ++blk) {
            EngineInputs in;  lp.gather(in, lIn, 4, F);
            EngineOutputs out; lp.prepareOutputs(out);
            stubEngine(in, out, F);
            for (unsigned n = 0; n < F; ++n) {
                const float a = in.fxARetL[n], b = in.fxARetR[n];
                if (!std::isfinite(a) || !std::isfinite(b)) finite = false;
                const float m = std::max(std::fabs(a), std::fabs(b));
                if (m > peak) peak = m;
            }
            lp.scatter(out, lOut, 4, F);
        }
        check(finite, "fx loop: 4000 blocks of a unity-gain internal loop stay finite (no NaN/Inf)");
        check(peak <= 1.0f + 1e-6f,
              "fx loop: a unity-gain internal loop stays BOUNDED (peak <= injected level), it does not build");
    }

    std::printf("native_patchbay_test: %s\n", g_fails == 0 ? "PASS" : "FAIL");
    return g_fails == 0 ? 0 : 1;
}
