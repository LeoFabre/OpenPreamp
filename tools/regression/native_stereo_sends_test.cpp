// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// native_stereo_sends_test.cpp — Story 1.3: stereo send buses + downstream FX.
//
// Drives the full 14-arg InputCore::process() and asserts the send-bus topology
// this story establishes. The headline bug being fixed: the mono send feed used
// to be `sm = sL` (LEFT CHANNEL ONLY), so a hard-RIGHT A/B source was completely
// silent into grain / verb / subroar / punch.
//
//   AC1  mono sum       : asserted in TWO complementary ways, because neither
//                         alone is sufficient.
//                         (a) SUM behaviour — pinned against input C (mono input,
//                             provably unchanged: for C, stripL == stripR so
//                             0.5*(L+R) == L both before and after this story).
//                             Strips are linear (SAT off) and x2 is exact in
//                             IEEE-754, so with sm = k*(sL+sR):
//                                 A mono @x  → k*2*strip(x)
//                                 A left @2x → k*2*strip(x)
//                                 A right@2x → k*2*strip(x)
//                                 C      @x  → k*2*strip(x)
//                             All four agree, which catches `sm = sL` (left/right
//                             break) but is INVARIANT IN k.
//                         (b) THE COEFFICIENT — k cancels in every comparison
//                             internal to the mono bus, so (a) alone would pass a
//                             bare `sL + sR`, i.e. +6 dB on every centred source.
//                             Pinned with an absolute golden master peak instead.
//                             Verified 2026-07-19 by temporarily setting k = 1:
//                             every assertion in (a) still passed, only the pin
//                             failed. The story text previously claimed (a) caught
//                             this; it does not.
//   AC2  echo  : stereo — hard-left A → echo return L only.
//   AC3  punch : stereo — hard-left A → BigKnob/Moses dry L only.
//   AC4  siren feeds the echo bus on BOTH channels (siren is a mono generator,
//         so this guards against dropping/duplicating a channel, not against a
//         L/R swap — see the story's completion notes).
//   AC5/6/7  verb, grain and subroar are INTENTIONALLY mono: their OUTPUT must be
//         independent of the input pan (centred / hard-left / hard-right all give
//         the same L and the same R). Note this is NOT "L == R at the output":
//         Freeverb legitimately returns a stereo field from a mono input (its L/R
//         comb+allpass tuning offset), which is exactly why the mono send is not a
//         stereo collapse. Asserted so the convention can't drift silently.
//
// Both a hard-LEFT and a hard-RIGHT case are exercised on every bus — story 1.2's
// review found a test that only covered one side would have passed a copy-paste slip.
//
//  tools/crossbuild/build-tests.sh tools/regression/native_stereo_sends_test.cpp
#include "InputCore.h"
#include "Params.h"
#include <cstdio>
#include <cmath>
#include <algorithm>

using P = ParamId;
static void set(InputCore& c, P id, float v){ ParamMsg m; m.id=(uint16_t)id; m.v=v; c.pushParam(m); }
static float blockPeak(const float* x, unsigned n){ float m=0; for(unsigned i=0;i<n;++i) m=std::max(m,std::fabs(x[i])); return m; }

enum Bus  { ECHO = 0, GRAIN, ROAR, VERB, PUNCH };
// B and D are exercised as well as A and C: A/C alone left the SECOND stereo input
// and the SECOND mono input untested on every bus — the same single-side blind spot
// story 1.2's review flagged. Added by the story-1.3 code review.
enum Src  { SRC_A = 0, SRC_B, SRC_C, SRC_D };
enum Pan  { MONO = 0, LEFT, RIGHT };

static const char* busName(int b){
    switch(b){ case ECHO: return "echo"; case GRAIN: return "grain"; case ROAR: return "subroar";
               case VERB: return "verb"; default: return "punch"; }
}
// Send slot param per bus, for inputs A and C (slot map: 1=echo 2=grain 3=subroar
// 4=verb 5=dry/moses 6=fxA 7=fxB 8=filter/punch).
static const char* srcName(int s){
    switch(s){ case SRC_A: return "A"; case SRC_B: return "B"; case SRC_C: return "C"; default: return "D"; }
}
static bool srcIsStereo(int s){ return s == SRC_A || s == SRC_B; }
static P sendParam(int bus, int src){
    switch (src) {
    case SRC_A:
        switch(bus){ case ECHO: return P::SENDS_A_G1; case GRAIN: return P::SENDS_A_G2;
                     case ROAR: return P::SENDS_A_G3; case VERB: return P::SENDS_A_G4;
                     default:   return P::SENDS_A_G8; }
    case SRC_B:
        switch(bus){ case ECHO: return P::SENDS_B_G1; case GRAIN: return P::SENDS_B_G2;
                     case ROAR: return P::SENDS_B_G3; case VERB: return P::SENDS_B_G4;
                     default:   return P::SENDS_B_G8; }
    case SRC_C:
        switch(bus){ case ECHO: return P::SENDS_C_G1; case GRAIN: return P::SENDS_C_G2;
                     case ROAR: return P::SENDS_C_G3; case VERB: return P::SENDS_C_G4;
                     default:   return P::SENDS_C_G8; }
    default:
        switch(bus){ case ECHO: return P::SENDS_D_G1; case GRAIN: return P::SENDS_D_G2;
                     case ROAR: return P::SENDS_D_G3; case VERB: return P::SENDS_D_G4;
                     default:   return P::SENDS_D_G8; }
    }
}

int main(){
    const float fs = 48000.f;
    const unsigned BLOCK = 32;
    // The send-gain smoother steps once per block with a per-sample coefficient, so
    // killing the dry send (default 1.0) down to the 1e-7 snap threshold takes
    // ~3900 blocks. Over-warm so the dry/moses path truly reaches hard mute and the
    // master output reflects ONLY the bus under test.
    //
    // CRITICAL: warm on SILENCE, then drive. Warming with signal would push the
    // still-open dry/Moses send during the glide, and a centred source @x and a
    // hard-left source @2x feed the STEREO dry bus differently — leaving Moses and
    // the master limiter in slightly different states and breaking the parity
    // assertions for a reason that has nothing to do with the mono sum law.
    const unsigned WARM  = 6000;   // silence: settle send gains + biquads
    const unsigned DRIVE = 600;    // signal: settle the bus under test
    unsigned failures = 0;
    auto check = [&](const char* tag, bool ok){ std::printf("  [%s] %s\n", ok?"PASS":"FAIL", tag); if(!ok) ++failures; };

    // Run one (bus, source, pan, amplitude) configuration for WARM+1 blocks and
    // return the LAST block's master peaks.
    auto run = [&](int bus, int src, int pan, float amp, float& oLpk, float& oRpk){
        InputCore core; core.setSampleRate(fs); core.applyDefaults(); core.loadSamples();
        // Kill the dry/moses send on every input: master then carries only the
        // bus under test.
        for (P s : {P::SENDS_A_G5,P::SENDS_B_G5,P::SENDS_C_G5,P::SENDS_D_G5}) set(core, s, 0.f);
        // Silence the always-on generators (they sum into master independently of
        // the sends) so they can't mask the bus under test.
        set(core, P::SAMPLER_GAIN, 0.f);
        set(core, P::SIREN_VOLUME, 0.f);
        // Echo: bypass the Dubwize delay so the echo SEND BUS itself is what reaches
        // the return strip (pass-through). Otherwise the ping-pong/crossfeed stages
        // would smear L into R and the stereo assertion would test Dubwize, not the bus.
        if (bus == ECHO) set(core, P::DUBWIZE_DELAY_ENABLED, 0.f);
        // Subroar: since 2026-11-16 its master feed carries Moses' allpass rotation
        // (phase alignment) unless MOSES_BYPASS is on. A rotation reshuffles the
        // peak of this noise probe's last block, which says nothing about the send
        // sum law the AC1 pin checks — so bypass it (the dry sends are dead anyway,
        // Moses carries nothing here) and keep the pin on the unrotated subroar.
        if (bus == ROAR) set(core, P::MOSES_BYPASS, 1.f);
        set(core, sendParam(bus, src), 1.0f);   // 0 dB into the bus under test

        float aL[BLOCK]={0},aR[BLOCK]={0},bL[BLOCK]={0},bR[BLOCK]={0},c[BLOCK]={0},d[BLOCK]={0};
        float retAL[BLOCK]={0},retAR[BLOCK]={0},retBL[BLOCK]={0},retBR[BLOCK]={0};
        float oL[BLOCK],oR[BLOCK]; float* out[2]={oL,oR};
        float sAL[BLOCK],sAR[BLOCK],sBL[BLOCK],sBR[BLOCK];
        unsigned seed=1;
        auto rnd=[&](){ seed=seed*1664525u+1013904223u; return ((int)(seed>>9)/4194304.0f)-1.0f; };
        for (unsigned blk=0; blk<WARM+DRIVE; ++blk){
            const bool driving = (blk >= WARM);
            for (unsigned i=0;i<BLOCK;++i){
                const float x = driving ? amp*rnd() : 0.f;
                // Only the source under test carries signal; the other three stay at 0.
                aL[i]=aR[i]=bL[i]=bR[i]=c[i]=d[i]=0.f;
                const float xl = (pan == RIGHT) ? 0.f : x;   // stereo sources honour pan
                const float xr = (pan == LEFT)  ? 0.f : x;
                switch (src) {
                case SRC_A: aL[i]=xl; aR[i]=xr; break;
                case SRC_B: bL[i]=xl; bR[i]=xr; break;
                case SRC_C: c[i]=x;   break;    // mono: pan is meaningless, always centre
                default:    d[i]=x;   break;
                }
            }
            core.process(aL,aR,bL,bR,c,d,out, retAL,retAR,retBL,retBR, sAL,sAR,sBL,sBR, BLOCK);
        }
        oLpk=blockPeak(oL,BLOCK); oRpk=blockPeak(oR,BLOCK);
    };

    // Siren → echo bus, no input signal. Siren is a MONO generator (SirenEngine
    // adds the same sample to every channel), so this checks that both echo
    // channels are fed, at the same level.
    auto runSiren = [&](float& oLpk, float& oRpk){
        InputCore core; core.setSampleRate(fs); core.applyDefaults(); core.loadSamples();
        for (P s : {P::SENDS_A_G5,P::SENDS_B_G5,P::SENDS_C_G5,P::SENDS_D_G5}) set(core, s, 0.f);
        set(core, P::SAMPLER_GAIN, 0.f);
        // The volume sits upstream of the send, and 0 is now a true zero: keep the siren barely open
        // (-60 dB) rather than shut, so the echo bus at 0 dB still has something to carry.
        set(core, P::SIREN_VOLUME, 0.001f);
        set(core, P::SIREN_TRIGGER, 1.f);    // …but keep it powered so it generates
        set(core, P::SIREN_ECHO_SEND, 1.0f); // …and feeds the echo bus at 0 dB
        set(core, P::DUBWIZE_DELAY_ENABLED, 0.f);
        float aL[BLOCK]={0},aR[BLOCK]={0},bL[BLOCK]={0},bR[BLOCK]={0},c[BLOCK]={0},d[BLOCK]={0};
        float retAL[BLOCK]={0},retAR[BLOCK]={0},retBL[BLOCK]={0},retBR[BLOCK]={0};
        float oL[BLOCK],oR[BLOCK]; float* out[2]={oL,oR};
        float sAL[BLOCK],sAR[BLOCK],sBL[BLOCK],sBR[BLOCK];
        for (unsigned blk=0; blk<WARM+DRIVE; ++blk)
            core.process(aL,aR,bL,bR,c,d,out, retAL,retAR,retBL,retBR, sAL,sAR,sBL,sBR, BLOCK);
        oLpk=blockPeak(oL,BLOCK); oRpk=blockPeak(oR,BLOCK);
    };

    // Relative closeness helper for the parity assertions.
    auto near = [](float a, float b, float rel){
        const float m = std::max(std::fabs(a), std::fabs(b));
        return m < 1e-9f ? true : std::fabs(a-b) <= rel*m;
    };

    const float X = 0.1f;   // reference amplitude; hard-panned cases use 2*X
    // The parity cases are expected to agree BIT-EXACTLY: the strips are linear
    // (saturator off by default) and scaling by 2 is exact in IEEE-754, so
    // 0.5*(2y+0), 0.5*(0+2y) and 0.5*(y+y) all produce the identical send feed.
    // Tolerance is a hair of slack, not a licence for drift.
    const float kParityTol = 1e-6f;

    // ── AC1 + AC5/6/7 — the three INTENTIONALLY MONO buses ────────────────────
    // Every stereo input (A and B) is exercised against every mono bus, and the
    // mono inputs (C and D) are both used as parity references. Covering only A/C
    // would leave a copy-paste slip on B or D invisible.
    for (int bus : {GRAIN, ROAR, VERB})
    for (int src : {SRC_A, SRC_B}) {
        const int ref = (src == SRC_A) ? SRC_C : SRC_D;   // pair A↔C, B↔D
        std::printf("=== Story 1.3 mono send bus: %s (stereo src %s, ref %s) ===\n",
                    busName(bus), srcName(src), srcName(ref));
        float cL,cR, mL,mR, lL,lR, rL,rR;
        run(bus, ref, MONO,  X,     cL,cR);   // reference: a MONO input
        run(bus, src, MONO,  X,     mL,mR);   // stereo src centred
        run(bus, src, LEFT,  2.f*X, lL,lR);   // hard-left,  same mono sum
        run(bus, src, RIGHT, 2.f*X, rL,rR);   // hard-right, same mono sum
        std::printf("  [dbg %s/%s] ref=%.6f/%.6f  mono=%.6f/%.6f  left=%.6f/%.6f  right=%.6f/%.6f\n",
                    busName(bus), srcName(src), cL,cR, mL,mR, lL,lR, rL,rR);

        char tag[160];
        std::snprintf(tag,sizeof tag,"%s/%s: reference (mono input %s) is audible",
                      busName(bus), srcName(src), srcName(ref));
        check(tag, cL > 1e-4f);
        // THE BUG: before this story a hard-right source vanished from these buses.
        std::snprintf(tag,sizeof tag,"%s/%s: hard-RIGHT source is not silent (the bug)", busName(bus), srcName(src));
        check(tag, rL > 1e-4f);
        std::snprintf(tag,sizeof tag,"%s/%s: hard-LEFT source is not silent", busName(bus), srcName(src));
        check(tag, lL > 1e-4f);
        // Mono-parity: proves the feed is a SUM (both channels contribute, and a
        // hard-panned source at 2x lands at the same level as a centred one at x).
        // NOTE: these three are INVARIANT IN THE SUM COEFFICIENT — see the absolute
        // pin below. `sm = k*(sL+sR)` gives k*2*strip(x) for all four cases at any k,
        // so they cannot by themselves distinguish 0.5*(L+R) from a bare (L+R).
        std::snprintf(tag,sizeof tag,"%s/%s: centred == mono ref (feed is a sum)", busName(bus), srcName(src));
        check(tag, near(mL, cL, kParityTol));
        std::snprintf(tag,sizeof tag,"%s/%s: hard-left @2x == centred @x (sum law)", busName(bus), srcName(src));
        check(tag, near(lL, cL, kParityTol));
        std::snprintf(tag,sizeof tag,"%s/%s: hard-right @2x == centred @x (sum law)", busName(bus), srcName(src));
        check(tag, near(rL, cL, kParityTol));
        // AC5/6/7: these buses are mono BY DESIGN — the RETURN must not depend on
        // the input pan. (Not "L == R": Freeverb returns a stereo field from a mono
        // input by construction; that is the point of D1.)
        std::snprintf(tag,sizeof tag,"%s/%s: intentionally mono — R pan-independent (centred)", busName(bus), srcName(src));
        check(tag, near(mR, cR, kParityTol));
        std::snprintf(tag,sizeof tag,"%s/%s: intentionally mono — R pan-independent (hard-left)", busName(bus), srcName(src));
        check(tag, near(lR, cR, kParityTol));
        std::snprintf(tag,sizeof tag,"%s/%s: intentionally mono — R pan-independent (hard-right)", busName(bus), srcName(src));
        check(tag, near(rR, cR, kParityTol));
    }

    // ── AC2 / AC3 — the two STEREO buses ──────────────────────────────────────
    // Both stereo inputs are exercised (A and B), not just A.
    for (int bus : {ECHO, PUNCH})
    for (int src : {SRC_A, SRC_B}) {
        std::printf("=== Story 1.3 stereo send bus: %s (src %s) ===\n", busName(bus), srcName(src));
        float mL,mR, lL,lR, rL,rR;
        run(bus, src, MONO,  X, mL,mR);
        run(bus, src, LEFT,  X, lL,lR);
        run(bus, src, RIGHT, X, rL,rR);
        std::printf("  [dbg %s/%s] mono=%.6f/%.6f  left=%.6f/%.6f  right=%.6f/%.6f\n",
                    busName(bus), srcName(src), mL,mR, lL,lR, rL,rR);

        char tag[160];
        std::snprintf(tag,sizeof tag,"%s/%s: centred source is audible on both channels", busName(bus), srcName(src));
        check(tag, mL > 1e-4f && mR > 1e-4f);
        std::snprintf(tag,sizeof tag,"%s/%s: STEREO — hard-left source -> L only", busName(bus), srcName(src));
        check(tag, lL > 1e-4f && lR < 1e-5f);
        std::snprintf(tag,sizeof tag,"%s/%s: STEREO — hard-right source -> R only", busName(bus), srcName(src));
        check(tag, rR > 1e-4f && rL < 1e-5f);
        // A centred source must not change level vs before (both channels carry it).
        std::snprintf(tag,sizeof tag,"%s/%s: centred source L == R", busName(bus), srcName(src));
        check(tag, near(mL, mR, kParityTol));
    }

    // ── AC2 (real Dubwize) — the echo PROCESSOR carries the stereo image ───────
    // The ECHO cases above deliberately bypass Dubwize so they test the send BUS in
    // isolation. That leaves AC2's actual claim — "Dubwize is already a 2-channel
    // processor" — unverified: a Dubwize that collapsed to mono internally would
    // pass every assertion above. This drives it ENABLED and asserts the image
    // survives the processor. Added by the story-1.3 code review.
    //
    // Ping-pong is left at its default: the assertion is deliberately weak
    // (L clearly dominant on a hard-left source, not "R silent"), because the
    // ping-pong and crossfeed stages are DESIGNED to move energy across channels.
    // Asserting silence on R would be asserting Dubwize is broken.
    {
        std::printf("=== Story 1.3 AC2: Dubwize ENABLED preserves the stereo image ===\n");
        auto runEchoLive = [&](int pan, float& oL, float& oR){
            InputCore core; core.setSampleRate(fs); core.applyDefaults(); core.loadSamples();
            for (P s : {P::SENDS_A_G5,P::SENDS_B_G5,P::SENDS_C_G5,P::SENDS_D_G5}) set(core, s, 0.f);
            set(core, P::SAMPLER_GAIN, 0.f);
            set(core, P::SIREN_VOLUME, 0.f);
            set(core, P::SENDS_A_G1, 1.0f);              // A -> echo, 0 dB
            // Dubwize LEFT ENABLED (this is the whole point of this block).
            float aL[BLOCK]={0},aR[BLOCK]={0},bL[BLOCK]={0},bR[BLOCK]={0},c[BLOCK]={0},d[BLOCK]={0};
            float rAL[BLOCK]={0},rAR[BLOCK]={0},rBL[BLOCK]={0},rBR[BLOCK]={0};
            float o0[BLOCK],o1[BLOCK]; float* out[2]={o0,o1};
            float sAL[BLOCK],sAR[BLOCK],sBL[BLOCK],sBR[BLOCK];
            unsigned seed=1; auto rnd=[&](){ seed=seed*1664525u+1013904223u; return ((int)(seed>>9)/4194304.0f)-1.0f; };
            float pkL=0.f, pkR=0.f;
            for (unsigned blk=0; blk<WARM+DRIVE; ++blk){
                const bool driving = (blk >= WARM);
                for (unsigned i=0;i<BLOCK;++i){
                    const float x = driving ? X*rnd() : 0.f;
                    aL[i] = (pan == RIGHT) ? 0.f : x;
                    aR[i] = (pan == LEFT)  ? 0.f : x;
                }
                core.process(aL,aR,bL,bR,c,d,out, rAL,rAR,rBL,rBR, sAL,sAR,sBL,sBR, BLOCK);
                // Peak over the whole DRIVE window: the delay taps arrive spread out
                // in time, so a single last-block peak would under-report a channel.
                if (driving) { pkL=std::max(pkL,blockPeak(o0,BLOCK)); pkR=std::max(pkR,blockPeak(o1,BLOCK)); }
            }
            oL=pkL; oR=pkR;
        };
        float lL,lR, rL,rR;
        runEchoLive(LEFT,  lL,lR);
        runEchoLive(RIGHT, rL,rR);
        std::printf("  [dbg dubwize] left=%.6f/%.6f  right=%.6f/%.6f\n", lL,lR, rL,rR);
        check("AC2: Dubwize live — hard-left source keeps L dominant", lL > lR * 1.5f);
        check("AC2: Dubwize live — hard-right source keeps R dominant", rR > rL * 1.5f);
        // The mirror property: swapping the input pan must swap the output balance.
        // A processor that mono-summed internally would give lL/lR == rL/rR.
        check("AC2: Dubwize live — image mirrors with the input pan",
              near(lL, rR, 5e-2f) && near(lR, rL, 5e-2f) && !near(lL, lR, 5e-2f));
    }

    // ── AC1 (absolute) — PIN THE SUM COEFFICIENT TO EXACTLY 0.5 ───────────────
    // Why this block exists: every parity assertion above compares one mono-bus
    // output to another mono-bus output. The sum coefficient k in
    // `sm = k*(sL+sR)` is a COMMON GAIN on that bus, so it cancels in every such
    // comparison — a bare `sL + sR` (+6 dB on every centred source, the exact
    // regression AC1 forbids) passes all of them. Found by the story-1.3 code
    // review, which also showed the story's claim that "a bare sL + sR fails all
    // three against C" was false.
    //
    // Constraining k needs a reference OUTSIDE the mono bus. There is no way to
    // observe the mono bus directly (it is a local in process()), so we pin the
    // absolute master peak for a fixed, fully deterministic configuration.
    //
    // TO REGENERATE after a deliberate DSP change on the subroar path: run this
    // test, read the printed `measured` value, and paste it below. Do NOT
    // regenerate to make a red test go green without understanding WHY it moved —
    // a doubling (or halving) here means the send sum law changed.
    {
        std::printf("=== Story 1.3 AC1 absolute pin: sum coefficient == 0.5 ===\n");
        // Subroar chosen as the probe: of the three mono buses it has the shortest
        // and most static downstream path (valve saturator + LP), so the pinned
        // value is the least sensitive to unrelated tuning.
        // 2026-10-29: regenerated after the subroar GRILL rewrite (GrillDist.hpp, licensing
        // checklist step 8). The sum law did not move; the valve's absolute level at its default
        // Drive did (the new chain is tuned to the old one's level at Drive 40 on the audition demo;
        // on this probe signal it lands ~2 dB above). The pre-rewrite value was 0.01642077 (measured
        // 2026-07-19).
        const float kGolden   = 0.02071993f;  // measured 2026-10-29, k = 0.5
        const float kGoldenTol = 2e-3f;       // 0.2% — tight enough that a 2x shift
                                              // (k=1) misses by 3 orders of magnitude
        float gL, gR;
        run(ROAR, SRC_A, MONO, X, gL, gR);
        std::printf("  [dbg pin] measured=%.8f  expected=%.8f (k=0.5)  k=1 would give ~%.8f\n",
                    gL, kGolden, 2.f * kGolden);
        char tag[160];
        std::snprintf(tag, sizeof tag,
                      "AC1: subroar master peak pins the 0.5 sum law (measured %.8f)", gL);
        check(tag, near(gL, kGolden, kGoldenTol));
    }

    // ── AC4 — siren feeds BOTH echo channels ──────────────────────────────────
    {
        std::printf("=== Story 1.3 siren -> echo bus (stereo feed) ===\n");
        float sL,sR; runSiren(sL,sR);
        std::printf("  [dbg siren] L=%.6f R=%.6f\n", sL, sR);
        check("siren echo feed: L non-silent", sL > 1e-4f);
        check("siren echo feed: R non-silent", sR > 1e-4f);
        check("siren echo feed: L == R (siren is a mono generator)", near(sL, sR, kParityTol));
    }

    // ── Precondition: the strip saturator really is off by default ────────────
    // kParityTol = 1e-6 is justified above by "the strips are linear (saturator off
    // by default)" — but nothing set that param, so the whole parity gate silently
    // depended on applyDefaults(). If a future default arms SAT, the strips stop
    // being linear and the parity assertions become flaky rather than failing
    // honestly. Assert the assumption instead of relying on it.
    // Added by the story-1.3 code review.
    {
        std::printf("=== Story 1.3 precondition: strip saturator off by default ===\n");
        // static constexpr — reads the canonical default directly, no instance needed.
        const float satA = InputCore::defaultNorm(P::STRIP_A_SAT_ON);
        const float satB = InputCore::defaultNorm(P::STRIP_B_SAT_ON);
        std::printf("  [dbg sat] SAT_ON defaults: A=%.3f B=%.3f\n", satA, satB);
        check("parity tolerance assumes a LINEAR strip: SAT must default OFF",
              satA < 0.5f && satB < 0.5f);
    }

    // ── FX send-bus saturator (added by the story-1.3 code review) ────────────
    // The FX A/B sends go straight to OUT 6-9, bypassing the master limiter and
    // soft-clip. A soft saturator now guards them, defeatable via FX_SEND_SAT_ON.
    // Asserts: (1) a hot send is bounded when ON, (2) OFF is bit-transparent, so
    // the toggle genuinely removes the shaper rather than merely softening it.
    {
        std::printf("=== FX send protection: limiter + soft clip (2026-07-20) ===\n");
        auto runSend = [&](bool satOn, float amp, float& sendPk, float& busPkIfClean){
            InputCore core; core.setSampleRate(fs); core.applyDefaults(); core.loadSamples();
            for (P s : {P::SENDS_A_G5,P::SENDS_B_G5,P::SENDS_C_G5,P::SENDS_D_G5}) set(core, s, 0.f);
            set(core, P::SAMPLER_GAIN, 0.f);
            set(core, P::SIREN_VOLUME, 0.f);
            // `satOn` now drives the LIMITER + SOFT CLIP, not the withdrawn shaper.
            set(core, P::FXA_SEND_LIM_ENABLED,  satOn ? 1.f : 0.f);
            set(core, P::FXA_SEND_CLIP_ENABLED, satOn ? 1.f : 0.f);
            // All four inputs into FX A at 0 dB — the "hot send sum" case.
            for (P s : {P::SENDS_A_G6,P::SENDS_B_G6,P::SENDS_C_G6,P::SENDS_D_G6}) set(core, s, 1.0f);
            float aL[BLOCK],aR[BLOCK],bL[BLOCK],bR[BLOCK],c[BLOCK],dd[BLOCK];
            float rAL[BLOCK]={0},rAR[BLOCK]={0},rBL[BLOCK]={0},rBR[BLOCK]={0};
            float o0[BLOCK],o1[BLOCK]; float* out[2]={o0,o1};
            float sAL[BLOCK],sAR[BLOCK],sBL[BLOCK],sBR[BLOCK];
            float pk=0.f, raw=0.f;
            for (unsigned blk=0; blk<WARM+DRIVE; ++blk){
                const bool driving = (blk >= WARM);
                for (unsigned i=0;i<BLOCK;++i){
                    const float x = driving ? amp : 0.f;   // DC-ish: worst case for peak
                    aL[i]=aR[i]=bL[i]=bR[i]=c[i]=dd[i]=x;
                }
                core.process(aL,aR,bL,bR,c,dd,out, rAL,rAR,rBL,rBR, sAL,sAR,sBL,sBR, BLOCK);
                if (driving && blk > WARM + 100) pk = std::max(pk, blockPeak(sAL,BLOCK));
            }
            sendPk = pk; busPkIfClean = raw;
        };
        float onPk, offPk, dummy;
        runSend(true,  0.9f, onPk,  dummy);
        runSend(false, 0.9f, offPk, dummy);
        std::printf("  [dbg fxsat] hot send: ON=%.6f  OFF=%.6f\n", onPk, offPk);
        check("FX send protection ON bounds a hot send below the OFF level", onPk < offPk);
        check("FX send protection ON keeps the hot send under 1.0 (codec safe)", onPk < 1.0f);
        check("FX send protection OFF leaves the send unbounded (louder)", offPk > onPk);

        // Low-level transparency — and this is now an EXACT assertion, which is the
        // whole reason the saturator was replaced (2026-07-20).
        //
        // The old shaper (param_conv::fxSendSat) had no threshold: it was a smooth
        // curve with no linear region, so ON vs OFF differed at every amplitude.
        // Measured 2026-07-19 at x=0.08: ON=0.079745 vs OFF=0.079999, i.e. -0.028 dB
        // — inaudible, but a permanent tone change on quiet material, and the reason
        // this check could only ever be a tolerance.
        //
        // A knee-gated soft clip returns `x` untouched below the knee, so below it
        // the protection is BIT-transparent and ON must equal OFF exactly. Asserting
        // equality rather than nearness is what would catch a future "optimisation"
        // back to a thresholdless shaper.
        float onLow, offLow;
        runSend(true,  0.02f, onLow,  dummy);
        runSend(false, 0.02f, offLow, dummy);
        std::printf("  [dbg fxsend] quiet send: ON=%.6f  OFF=%.6f (expect identical)\n", onLow, offLow);
        check("FX send protection is BIT-transparent below the knee (ON == OFF)",
              onLow == offLow);
    }

    // NOTE on AC4 / the sampler: SirenEngine is a MONO generator (it adds the same
    // sample to every channel), so the siren assertions below prove both echo
    // channels are fed at equal level but CANNOT catch an L/R swap. The sampler is
    // the one stereo source that could, but it needs real stereo sample content on
    // the device, which this host test has no access to — asserting it here would
    // be theatre. Recorded rather than faked (story-1.3 code review).

    std::printf("=== %s (%u failures) ===\n", failures?"FAILURES":"ALL PASS", failures);
    return failures ? 1 : 0;
}
