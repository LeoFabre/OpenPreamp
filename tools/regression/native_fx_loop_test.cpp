// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// native_fx_loop_test.cpp — Story 1.2 external stereo FX-loop verification.
// Drives the full 14-arg InputCore::process() directly (the external-loop entry
// point the compat overloads can't reach) and asserts, for BOTH loops A and B
// (the hand-duplicated L/R + A/B code is the whole risk of this change):
//   1. SEND BREAKOUT: with an input's FX send (G6 for A, G7 for B) at 0 dB, the
//      fxSend L/R buses carry the stereo signal to the (would-be) hardware OUT.
//   2. STEREO PRESERVED on the send: a hard-panned source keeps its side in the
//      send buses (L only → sendL non-zero, sendR ~0).
//   3. RETURN INGEST + MASTER SUM: feeding a stereo return produces a non-silent,
//      finite contribution in master (through the return strip).
//   4. SILENT UNPATCHED: silent returns → the FX loop adds silence to master
//      (external-loop semantic: with the return open, master gets no FX signal).
//   5. STEREO RETURN: a hard-panned return (L only) keeps its side into master.
//   6. BAND-LIMIT: a DC return is rejected by the return-strip HP (default ~80 Hz)
//      → master near-silent, proving the Low-cut filter is actually armed (vs the
//      broadband return in (3) which passes). This is the only spectral check.
// NOTE: this is NOT a byte-identical regression of the rest of the chain — it only
// isolates and exercises the FX-loop path.
//
//  c++ -std=c++17 -O2 -I native-preamp -I native-preamp/dsp/freeverb \
//      -I native-preamp/dsp/sampletower \
//      native-preamp/dsp/freeverb/revmodel.cpp native-preamp/dsp/freeverb/comb.cpp \
//      native-preamp/dsp/freeverb/allpass.cpp native-preamp/dsp/sampletower/AudioFile.cpp \
//      tools/regression/native_fx_loop_test.cpp -o /tmp/fxloop && /tmp/fxloop
#include "InputCore.h"
#include "Params.h"
#include <cstdio>
#include <cmath>
#include <vector>
#include <algorithm>

using P = ParamId;
static void set(InputCore& c, P id, float v){ ParamMsg m; m.id=(uint16_t)id; m.v=v; c.pushParam(m); }
static float blockPeak(const float* x, unsigned n){ float m=0; for(unsigned i=0;i<n;++i) m=std::max(m,std::fabs(x[i])); return m; }

int main(){
    const float fs = 48000.f;
    const unsigned BLOCK = 32;
    // Send-gain smoother steps ONCE PER BLOCK with a per-sample coeff (~0.996), so
    // its effective glide is ~240 blocks; killing the dry send (default 1.0) to the
    // 1e-7 snap threshold takes ~3900 blocks. Over-warm so dry truly reaches 0.
    const unsigned WARM = 6000;     // settle send-gain smoothers + biquads
    unsigned failures = 0;
    auto check = [&](const char* tag, bool ok){ std::printf("  [%s] %s\n", ok?"PASS":"FAIL", tag); if(!ok) ++failures; };

    // ── Helper: run one configuration for WARM+1 blocks (so smoothers/biquads have
    // converged) and capture the LAST block's master out + the DRIVEN loop's send
    // buses. `loopB` selects the FX-B path (send G7, fxB return, FXB_STRIP_GAIN)
    // instead of FX-A, so both hand-duplicated loops get identical coverage.
    // `dcReturn` feeds a constant (DC) return instead of noise, for the band-limit
    // check — the return-strip HP must reject it.
    // Pan is a TRI-STATE, not a bool. The original `panLeftInput` / `panLeftReturn`
    // booleans could only express "centre" or "hard-left", so a transposed
    // fxAStripR_.process(fxARetL, ...) — or a send that dropped R — passed every
    // assertion. Story 1.3's own test header warns about exactly this trap; the
    // 1.2 test still had it. Fixed by the story-1.3 code review (2026-07-19).
    enum Pan { CENTRE = 0, HARD_L, HARD_R };
    auto run = [&](bool loopB, bool driveInput, int panInput,
                   bool driveReturn, int panReturn, bool dcReturn,
                   float& outLpk, float& outRpk, float& sendLpk, float& sendRpk){
        InputCore core; core.setSampleRate(fs); core.applyDefaults(); core.loadSamples();
        // Kill the dry/moses send so master reflects ONLY the FX-loop contribution.
        for (P s : {P::SENDS_A_G5,P::SENDS_B_G5,P::SENDS_C_G5,P::SENDS_D_G5}) set(core, s, 0.f);
        // Silence the always-on dry generators (siren/sampler feed master directly,
        // independent of the sends — line "outL += sirL + spL") so they don't mask
        // the FX-loop signal we're isolating. Device has SampleTower slots loaded.
        set(core, P::SAMPLER_GAIN, 0.f);
        set(core, P::SIREN_VOLUME, 0.f);
        // input A → the selected FX send (G6=fxA, G7=fxB) at 0 dB; drive the matching return strip.
        set(core, loopB ? P::SENDS_A_G7 : P::SENDS_A_G6, driveInput ? 1.0f : 0.f);
        // Return strip at the SHIPPED default (0.71429 = 0 dB), not norm 1.0 — norm 1
        // is the TOP of the StripGain law (+24 dB), so every threshold below used to be
        // calibrated against a path boosted 24 dB above what the product actually runs.
        // The old comment "return strip norm 1" read as "unity"; it was not.
        // Fixed by the story-1.3 code review (2026-07-19).
        set(core, loopB ? P::FXB_STRIP_GAIN : P::FXA_STRIP_GAIN,
            InputCore::defaultNorm(loopB ? P::FXB_STRIP_GAIN : P::FXA_STRIP_GAIN)); // 0 dB
        float aL[BLOCK],aR[BLOCK],bL[BLOCK]={0},bR[BLOCK]={0},c[BLOCK]={0},d[BLOCK]={0};
        float retAL[BLOCK]={0},retAR[BLOCK]={0},retBL[BLOCK]={0},retBR[BLOCK]={0};
        float oL[BLOCK],oR[BLOCK]; float* out[2]={oL,oR};
        float sAL[BLOCK],sAR[BLOCK],sBL[BLOCK],sBR[BLOCK];
        unsigned seed=1;
        auto rnd=[&](){ seed=seed*1664525u+1013904223u; return ((int)(seed>>9)/4194304.0f)-1.0f; };
        for (unsigned blk=0; blk<WARM+1; ++blk){
            for (unsigned i=0;i<BLOCK;++i){
                const float x = driveInput ? 0.4f*rnd() : 0.f;
                aL[i]= (panInput == HARD_R) ? 0.f : x;
                aR[i]= (panInput == HARD_L) ? 0.f : x;
                const float rr = driveReturn ? (dcReturn ? 0.4f : 0.4f*rnd()) : 0.f;
                const float rL = (panReturn == HARD_R) ? 0.f : rr;
                const float rR = (panReturn == HARD_L) ? 0.f : rr;
                // Route the return into the selected loop; the other loop stays silent.
                retAL[i]= loopB ? 0.f : rL; retAR[i]= loopB ? 0.f : rR;
                retBL[i]= loopB ? rL  : 0.f; retBR[i]= loopB ? rR  : 0.f;
            }
            core.process(aL,aR,bL,bR,c,d,out,
                         retAL,retAR,retBL,retBR,
                         sAL,sAR,sBL,sBR, BLOCK);
        }
        outLpk=blockPeak(oL,BLOCK); outRpk=blockPeak(oR,BLOCK);
        // Capture the DRIVEN loop's send buses (A→sA*, B→sB*).
        sendLpk=blockPeak(loopB?sBL:sAL,BLOCK); sendRpk=blockPeak(loopB?sBR:sAR,BLOCK);
    };

    float oL,oR,sL,sR;

    // Exercise both FX loops identically (loopB=false → FX A, loopB=true → FX B).
    for (int lb = 0; lb <= 1; ++lb) {
        const bool loopB = (lb != 0);
        const char* nm = loopB ? "FX-B" : "FX-A";
        std::printf("=== Story 1.2 external %s loop ===\n", nm);

        // (0) Silent baseline: nothing driven, generators muted → master silent.
        run(loopB, /*driveInput*/false, CENTRE, /*driveReturn*/false, CENTRE, /*dc*/false, oL,oR,sL,sR);
        std::printf("  [dbg %s t0 silent]      oL=%.6f oR=%.6f\n", nm, oL,oR);
        check("silent baseline: master silent", oL < 1e-4f && oR < 1e-4f);

        // (1) Send breakout: A drives the FX send buses; with the return unpatched,
        // the FX loop adds silence to master (AC 1/4/8 external-loop semantic).
        run(loopB, /*driveInput*/true, CENTRE, /*driveReturn*/false, CENTRE, /*dc*/false, oL,oR,sL,sR);
        std::printf("  [dbg %s t1 send]        oL=%.6f oR=%.6f sL=%.6f sR=%.6f\n", nm, oL,oR,sL,sR);
        check("send breakout: send L non-silent", sL > 0.01f);
        check("send breakout: send R non-silent", sR > 0.01f);
        check("unpatched return: master silent", oL < 1e-4f && oR < 1e-4f);

        // (2) Hard-left input keeps its side in the send buses (stereo send).
        run(loopB, /*driveInput*/true, HARD_L, false, CENTRE, /*dc*/false, oL,oR,sL,sR);
        check("stereo send: hard-left input -> sendL only", sL > 0.01f && sR < 1e-4f);
        // MIRROR CASE — without this, a send that ignored R entirely still passed.
        run(loopB, /*driveInput*/true, HARD_R, false, CENTRE, /*dc*/false, oL,oR,sL,sR);
        check("stereo send: hard-right input -> sendR only", sR > 0.01f && sL < 1e-4f);

        // (3) Patched return (input not driven) → non-silent master contribution.
        run(loopB, /*driveInput*/false, CENTRE, /*driveReturn*/true, CENTRE, /*dc*/false, oL,oR,sL,sR);
        std::printf("  [dbg %s t3 return]      oL=%.6f oR=%.6f\n", nm, oL,oR);
        check("patched return: master L non-silent", oL > 0.001f);
        check("patched return: master R non-silent", oR > 0.001f);
        check("patched return: output finite", std::isfinite(oL) && std::isfinite(oR));

        // (5) Hard-left return keeps its side into master (stereo return).
        run(loopB, /*driveInput*/false, false, /*driveReturn*/true, /*panLeftReturn*/true, /*dc*/false, oL,oR,sL,sR);
        std::printf("  [dbg %s t5 hardleft-ret] oL=%.6f oR=%.6f\n", nm, oL,oR);
        check("stereo return: hard-left return -> master L only", oL > 0.001f && oR < 1e-4f);

        // (6) Band-limit: a DC return is rejected by the return-strip HP (~80 Hz),
        // so master stays near-silent — proving the Low-cut filter is actually armed
        // (contrast with the broadband return in (3), which passes at oL > 0.001).
        run(loopB, /*driveInput*/false, CENTRE, /*driveReturn*/true, CENTRE, /*dc*/true, oL,oR,sL,sR);
        std::printf("  [dbg %s t6 dc-return]   oL=%.6f oR=%.6f\n", nm, oL,oR);
        check("band-limit: DC return rejected by HP (master near-silent)", oL < 1e-3f && oR < 1e-3f);
    }

    std::printf("=== %s (%u failures) ===\n", failures?"FAILURES":"ALL PASS", failures);
    return failures ? 1 : 0;
}
