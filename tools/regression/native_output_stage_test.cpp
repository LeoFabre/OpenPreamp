// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// native_output_stage_test.cpp — Story 1.4: the output stage.
//
// What used to be "the master output" is now an internal BUS (post MasterEq, post
// MasterLimiter). Two stages tap it read-only, each `gain -> limiter + soft clip`:
//   MASTER_GAIN / MASTER_OUT_*  -> OUT 0,1
//   BOOTH_GAIN  / BOOTH_OUT_*   -> OUT 2,3
//
//   AC2  independence : sweeping one output's gain leaves the OTHER output
//                       bit-identical. This is the assertion that catches an
//                       accidental write to the shared bus (outL/outR are the
//                       caller's buffers, mutated in place by the whole master
//                       chain — the output stages must only READ them).
//   AC3  gain law     : normToLinBoost. norm 0.8333333 = 0 dB (output == bus),
//                       norm 0 = EXACTLY 0, norm 1.0 = +12 dB. Pinned for BOTH
//                       outputs and BOTH channels.
//   AC4  neutral pass : protection OFF + gains at unity => output BIT-IDENTICAL
//                       to the bus.
//   AC6  bound        : +12 dB into a hot bus, protection ON, stays below the
//                       CONFIGURED ceiling. Asserted against a NON-DEFAULT ceiling
//                       so the assertion cannot pass by algebra alone.
//   AC7  gain glide   : sweeping a gain mid-run does not step the waveform.
//   AC13 default cfg  : with NOTHING touched — gains and protection at their
//                       shipped defaults — a bus below the knee passes through
//                       bit-identically. This is the state the box boots into, and
//                       the one the withdrawn saturator silently coloured.
//
// NOTE ON WHAT EACH ASSERTION IS INVARIANT UNDER (story-1.3 review lesson): the
// gain law cannot be pinned by comparing one output to itself — the gain is a
// common scale on that output and cancels. Every level assertion here is therefore
// output-vs-BUS, and the bus is not scaled by the output gains.
//
//  tools/crossbuild/build-tests.sh tools/regression/native_output_stage_test.cpp
#include "InputCore.h"
#include "Params.h"
#include <cstdio>
#include <cmath>
#include <cstring>
#include <algorithm>

using P = ParamId;
static void set(InputCore& c, P id, float v){ ParamMsg m; m.id=(uint16_t)id; m.v=v; c.pushParam(m); }
static float blockPeak(const float* x, unsigned n){ float m=0; for(unsigned i=0;i<n;++i) m=std::max(m,std::fabs(x[i])); return m; }

static const unsigned BLOCK = 32;
// 0 dB on the normToLinBoost law. Taken from defaultNorm() rather than hardcoded
// (story-1.4 review): if the default ever moves, this test moves with it.
static const float UNITY = InputCore::defaultNorm(P::MASTER_GAIN);

// Captured result of one run: the last block of every relevant buffer, plus peaks.
struct Cap {
    float busL[BLOCK],  busR[BLOCK];
    float mstL[BLOCK],  mstR[BLOCK];
    float bthL[BLOCK],  bthR[BLOCK];
    float busPkL, busPkR, mstPkL, mstPkR, bthPkL, bthPkR;
    float mstMaxL, mstMaxR, bthMaxL, bthMaxR;  // max |sample| over the whole window
};

// Drive input A with deterministic noise at `amp` and capture the final block.
// `cfg` applies the params under test before the run.
template <typename Cfg>
static void run(float amp, Cfg cfg, Cap& out) {
    const float fs = 48000.f;
    InputCore core; core.setSampleRate(fs); core.applyDefaults(); core.loadSamples();
    // Silence the always-on generators so the bus carries only input A.
    set(core, P::SAMPLER_GAIN, 0.f);
    set(core, P::SIREN_VOLUME, 0.f);
    cfg(core);

    float aL[BLOCK],aR[BLOCK],bL[BLOCK]={0},bR[BLOCK]={0},c[BLOCK]={0},d[BLOCK]={0};
    float rAL[BLOCK]={0},rAR[BLOCK]={0},rBL[BLOCK]={0},rBR[BLOCK]={0};
    float busL[BLOCK],busR[BLOCK]; float* bus[2]={busL,busR};
    float sAL[BLOCK],sAR[BLOCK],sBL[BLOCK],sBR[BLOCK];
    float mL[BLOCK],mR[BLOCK],tL[BLOCK],tR[BLOCK];
    unsigned seed=1;
    auto rnd=[&](){ seed=seed*1664525u+1013904223u; return ((int)(seed>>9)/4194304.0f)-1.0f; };

    // Warm with SIGNAL: the EQ/limiter state must settle, and the gain glide
    // (10 ms = ~15 blocks here) must reach target before we measure. Both runs of a
    // bit-exact comparison share the same seed and block count, so their histories
    // are identical except for the param under test — which is the point.
    const unsigned WARM = 1200, MEASURE = 200;
    out.mstMaxL = out.mstMaxR = out.bthMaxL = out.bthMaxR = 0.f;
    for (unsigned blk=0; blk<WARM+MEASURE; ++blk){
        for (unsigned i=0;i<BLOCK;++i){ const float x = amp*rnd(); aL[i]=x; aR[i]=x; }
        core.process(aL,aR,bL,bR,c,d,bus, rAL,rAR,rBL,rBR, sAL,sAR,sBL,sBR,
                     mL,mR,tL,tR, BLOCK);
        if (blk >= WARM) {
            // L and R tracked SEPARATELY — collapsing them hid transposition bugs
            // in the 1.2 and 1.3 tests (story-1.4 review).
            out.mstMaxL = std::max(out.mstMaxL, blockPeak(mL,BLOCK));
            out.mstMaxR = std::max(out.mstMaxR, blockPeak(mR,BLOCK));
            out.bthMaxL = std::max(out.bthMaxL, blockPeak(tL,BLOCK));
            out.bthMaxR = std::max(out.bthMaxR, blockPeak(tR,BLOCK));
        }
    }
    std::memcpy(out.busL,busL,sizeof busL); std::memcpy(out.busR,busR,sizeof busR);
    std::memcpy(out.mstL,mL,sizeof mL);     std::memcpy(out.mstR,mR,sizeof mR);
    std::memcpy(out.bthL,tL,sizeof tL);     std::memcpy(out.bthR,tR,sizeof tR);
    out.busPkL = blockPeak(busL,BLOCK); out.busPkR = blockPeak(busR,BLOCK);
    out.mstPkL = blockPeak(mL,BLOCK);   out.mstPkR = blockPeak(mR,BLOCK);
    out.bthPkL = blockPeak(tL,BLOCK);   out.bthPkR = blockPeak(tR,BLOCK);
}

static bool bitEqual(const float* a, const float* b, unsigned n){
    for (unsigned i=0;i<n;++i) if (a[i] != b[i]) return false;
    return true;
}

int main(){
    unsigned failures = 0;
    auto check = [&](const char* tag, bool ok){ std::printf("  [%s] %s\n", ok?"PASS":"FAIL", tag); if(!ok) ++failures; };

    // Protection fully OFF + gains at unity. Used wherever the RAW gain law or a
    // bit-exact pass-through is under test.
    auto neutral = [](InputCore& c){
        set(c, P::MASTER_OUT_LIM_ENABLED,  0.f); set(c, P::MASTER_OUT_CLIP_ENABLED, 0.f);
        set(c, P::BOOTH_OUT_LIM_ENABLED,   0.f); set(c, P::BOOTH_OUT_CLIP_ENABLED,  0.f);
        set(c, P::MASTER_GAIN, UNITY);           set(c, P::BOOTH_GAIN, UNITY);
    };

    std::printf("=== Story 1.4: UNITY (from defaultNorm) = %.7f ===\n", UNITY);

    // ── AC13 — the SHIPPED DEFAULT configuration is transparent ───────────────
    // Nothing is touched: gains and protection sit at their defaults. Below the
    // soft-clip knee (-3 dBFS) and the limiter threshold (-1 dBFS) both stages are
    // pure pass-through, so the output must be BIT-IDENTICAL to the bus.
    //
    // This is the assertion the withdrawn saturator could never have passed: it had
    // no knee, so at its default mix it shaped the program at every level.
    {
        std::printf("=== Story 1.4 AC13: shipped DEFAULT config is bit-transparent ===\n");
        Cap r; run(0.10f, [](InputCore&){ /* touch nothing */ }, r);
        std::printf("  [dbg] busPk=%.6f/%.6f masterPk=%.6f/%.6f boothPk=%.6f/%.6f\n",
                    r.busPkL, r.busPkR, r.mstPkL, r.mstPkR, r.bthPkL, r.bthPkR);
        const float knee = nx::MasterLimiter::kDefaultKneeLin; // -3 dBFS, default soft-clip knee
        check("bus is audible (the test would be vacuous otherwise)", r.busPkL > 1e-4f);
        check("bus stays below the knee, so protection must be transparent here",
              r.busPkL < knee && r.busPkR < knee);
        check("AC13: master L bit-identical to bus L at DEFAULTS", bitEqual(r.mstL, r.busL, BLOCK));
        check("AC13: master R bit-identical to bus R at DEFAULTS", bitEqual(r.mstR, r.busR, BLOCK));
        check("AC13: booth  L bit-identical to bus L at DEFAULTS", bitEqual(r.bthL, r.busL, BLOCK));
        check("AC13: booth  R bit-identical to bus R at DEFAULTS", bitEqual(r.bthR, r.busR, BLOCK));
    }

    // ── AC4 — neutral pass-through is BIT-IDENTICAL to the bus ────────────────
    {
        std::printf("=== Story 1.4 AC4: protection OFF + unity gain == bus, bit-exact ===\n");
        Cap r; run(0.10f, neutral, r);
        check("AC4: master L bit-identical to bus L", bitEqual(r.mstL, r.busL, BLOCK));
        check("AC4: master R bit-identical to bus R", bitEqual(r.mstR, r.busR, BLOCK));
        check("AC4: booth  L bit-identical to bus L", bitEqual(r.bthL, r.busL, BLOCK));
        check("AC4: booth  R bit-identical to bus R", bitEqual(r.bthR, r.busR, BLOCK));
    }

    // ── AC2 — the two outputs are independent, and the bus is untouched ───────
    // The headline structural assertion: outL/outR are the caller's buffers and the
    // whole master chain mutates them in place. If either stage wrote to them
    // instead of only reading, sweeping one gain would move the other output.
    {
        std::printf("=== Story 1.4 AC2: output independence (bus is read-only) ===\n");
        Cap lo, mid, hi;
        run(0.10f, [&](InputCore& c){ neutral(c); set(c, P::BOOTH_GAIN, 0.f);   }, lo);
        run(0.10f, [&](InputCore& c){ neutral(c); set(c, P::BOOTH_GAIN, 0.5f);  }, mid);
        run(0.10f, [&](InputCore& c){ neutral(c); set(c, P::BOOTH_GAIN, 1.0f);  }, hi);
        std::printf("  [dbg] booth sweep -> boothPkL %.6f / %.6f / %.6f\n",
                    lo.bthPkL, mid.bthPkL, hi.bthPkL);
        check("booth gain actually moves booth (sweep is not a no-op)",
              hi.bthPkL > mid.bthPkL * 1.5f && mid.bthPkL > 1e-5f);
        check("AC2: master L unchanged while BOOTH_GAIN sweeps 0 -> 0.5",
              bitEqual(lo.mstL, mid.mstL, BLOCK));
        check("AC2: master R unchanged while BOOTH_GAIN sweeps 0 -> 0.5",
              bitEqual(lo.mstR, mid.mstR, BLOCK));
        check("AC2: master L unchanged while BOOTH_GAIN sweeps 0.5 -> 1.0",
              bitEqual(mid.mstL, hi.mstL, BLOCK));
        check("AC2: master R unchanged while BOOTH_GAIN sweeps 0.5 -> 1.0",
              bitEqual(mid.mstR, hi.mstR, BLOCK));
        check("AC2: the BUS itself is unchanged by BOOTH_GAIN",
              bitEqual(lo.busL, hi.busL, BLOCK) && bitEqual(lo.busR, hi.busR, BLOCK));

        // Mirror case — a one-sided test would miss a stage that writes the bus
        // only on the master path (story-1.2 / 1.3 review lesson).
        Cap mlo, mhi;
        run(0.10f, [&](InputCore& c){ neutral(c); set(c, P::MASTER_GAIN, 0.f);  }, mlo);
        run(0.10f, [&](InputCore& c){ neutral(c); set(c, P::MASTER_GAIN, 1.0f); }, mhi);
        check("master gain actually moves master", mhi.mstPkL > 1e-4f && mlo.mstPkL < 1e-9f);
        check("AC2 mirror: booth L unchanged while MASTER_GAIN sweeps 0 -> 1.0",
              bitEqual(mlo.bthL, mhi.bthL, BLOCK));
        check("AC2 mirror: booth R unchanged while MASTER_GAIN sweeps 0 -> 1.0",
              bitEqual(mlo.bthR, mhi.bthR, BLOCK));
        check("AC2 mirror: the BUS is unchanged by MASTER_GAIN",
              bitEqual(mlo.busL, mhi.busL, BLOCK) && bitEqual(mlo.busR, mhi.busR, BLOCK));
    }

    // ── AC3 — the gain law, pinned against the BUS (not against itself) ───────
    // Protection stays OFF throughout: this measures the RAW law, and a limiter
    // engaging would silently cap the +12 dB case and make the ratio meaningless.
    {
        std::printf("=== Story 1.4 AC3: gain law (normToLinBoost) ===\n");
        Cap unity, mute, boost;
        run(0.10f, neutral, unity);
        run(0.10f, [&](InputCore& c){ neutral(c); set(c, P::MASTER_GAIN, 0.f); set(c, P::BOOTH_GAIN, 0.f); }, mute);
        run(0.02f, [&](InputCore& c){ neutral(c); set(c, P::MASTER_GAIN, 1.f); set(c, P::BOOTH_GAIN, 1.f); }, boost);

        // norm 0.8333333 == 0 dB, on BOTH outputs and BOTH channels.
        check("AC3: norm 0.8333333 is unity, master L/R (output == bus)",
              bitEqual(unity.mstL, unity.busL, BLOCK) && bitEqual(unity.mstR, unity.busR, BLOCK));
        check("AC3: norm 0.8333333 is unity, booth L/R (output == bus)",
              bitEqual(unity.bthL, unity.busL, BLOCK) && bitEqual(unity.bthR, unity.busR, BLOCK));
        // norm 0 == EXACT zero, not "very small". This is what the relative snap buys.
        bool exactZero = true;
        for (unsigned i=0;i<BLOCK;++i)
            exactZero &= (mute.mstL[i]==0.f && mute.mstR[i]==0.f && mute.bthL[i]==0.f && mute.bthR[i]==0.f);
        check("AC3: norm 0 is EXACTLY 0 on both outputs, both channels (hard mute)", exactZero);
        // norm 1.0 == +12 dB == x3.98107. Measured against the BUS, which the
        // output gain does not scale — comparing boost-to-boost would prove nothing.
        // BOTH outputs and BOTH channels: the booth law was never pinned before.
        const float rML = boost.busPkL > 0.f ? boost.mstPkL / boost.busPkL : 0.f;
        const float rMR = boost.busPkR > 0.f ? boost.mstPkR / boost.busPkR : 0.f;
        const float rBL = boost.busPkL > 0.f ? boost.bthPkL / boost.busPkL : 0.f;
        const float rBR = boost.busPkR > 0.f ? boost.bthPkR / boost.busPkR : 0.f;
        std::printf("  [dbg] +12 dB vs bus: master %.5f/%.5f  booth %.5f/%.5f (expect 3.98107)\n",
                    rML, rMR, rBL, rBR);
        check("AC3: norm 1.0 is +12 dB, master L", std::fabs(rML - 3.98107f) < 0.02f);
        check("AC3: norm 1.0 is +12 dB, master R", std::fabs(rMR - 3.98107f) < 0.02f);
        check("AC3: norm 1.0 is +12 dB, booth  L", std::fabs(rBL - 3.98107f) < 0.02f);
        check("AC3: norm 1.0 is +12 dB, booth  R", std::fabs(rBR - 3.98107f) < 0.02f);
    }

    // ── AC6 — protection bounds a boosted output at its CONFIGURED ceiling ────
    // Asserted against a NON-DEFAULT ceiling (-3 dBFS) with the knee pushed down to
    // -12 dBFS. Against 1.0 the old saturator's bound was satisfied by algebra
    // alone and could not fail (story-1.4 review); against a configured ceiling the
    // assertion actually pins the clip law and the whole param plumbing.
    {
        std::printf("=== Story 1.4 AC6: +12 dB stays under the CONFIGURED ceiling ===\n");
        const float ceilLin = 0.7079458f;   // -3 dBFS, i.e. CLIP_CEILING norm 0
        Cap on, off;
        auto hot = [&](InputCore& c, bool protect){
            set(c, P::MASTER_GAIN, 1.f); set(c, P::BOOTH_GAIN, 1.f);
            set(c, P::MASTER_OUT_LIM_ENABLED,  protect?1.f:0.f);
            set(c, P::MASTER_OUT_CLIP_ENABLED, protect?1.f:0.f);
            set(c, P::BOOTH_OUT_LIM_ENABLED,   protect?1.f:0.f);
            set(c, P::BOOTH_OUT_CLIP_ENABLED,  protect?1.f:0.f);
            // Non-default ceiling + knee, so the bound cannot be met by algebra.
            set(c, P::MASTER_OUT_CLIP_CEILING, 0.f); set(c, P::MASTER_OUT_CLIP_KNEE, 0.f);
            set(c, P::BOOTH_OUT_CLIP_CEILING,  0.f); set(c, P::BOOTH_OUT_CLIP_KNEE,  0.f);
        };
        run(0.9f, [&](InputCore& c){ hot(c, true);  }, on);
        run(0.9f, [&](InputCore& c){ hot(c, false); }, off);
        std::printf("  [dbg] ceiling=%.6f | ON master=%.6f/%.6f booth=%.6f/%.6f | OFF master=%.6f/%.6f\n",
                    ceilLin, on.mstMaxL, on.mstMaxR, on.bthMaxL, on.bthMaxR, off.mstMaxL, off.mstMaxR);
        check("AC6: protection OFF genuinely exceeds the ceiling (else vacuous)",
              off.mstMaxL > ceilLin && off.mstMaxR > ceilLin);
        check("AC6: ON keeps MASTER L under the configured ceiling", on.mstMaxL <= ceilLin);
        check("AC6: ON keeps MASTER R under the configured ceiling", on.mstMaxR <= ceilLin);
        check("AC6: ON keeps BOOTH  L under the configured ceiling", on.bthMaxL <= ceilLin);
        check("AC6: ON keeps BOOTH  R under the configured ceiling", on.bthMaxR <= ceilLin);
        check("AC6: it is the protection that does it (ON < OFF)",
              on.mstMaxL < off.mstMaxL && on.bthMaxL < off.bthMaxL);
    }

    // ── AC7 — sweeping a GAIN mid-run glides instead of stepping ──────────────
    // The withdrawn design tested only the saturator toggle and left the brand-new
    // gain glide (outGainCoef_) untested (story-1.4 review). Drive a steady tone,
    // move the gain hard mid-run, and assert no sample-to-sample discontinuity.
    //
    // ⚠️ THIS TEST WAS VACUOUS UNTIL 2026-07-20 (story-1.4 SECOND review). A 110 Hz
    // sine of amplitude 0.5 at 48 kHz slews at 2*pi*110*0.5/48000 = 0.0072/sample,
    // which is already under the 0.012 bound — so a MASTER_GAIN that did NOTHING AT
    // ALL passed the "no waveform step" check. Asserting the absence of a step is
    // only meaningful alongside an assertion that the sweep actually happened. Hence
    // `reachedMute` below: the pair is the test, neither half is.
    //
    // Both channels and BOTH outputs, per Task 8 ("assert L and R separately on every
    // case") — the previous version measured master L only, so a booth glide that
    // stepped, or an R path wired to the unsmoothed target, went unseen.
    {
        std::printf("=== Story 1.4 AC7: gain sweep is clickless (and actually sweeps) ===\n");
        const float fs = 48000.f;
        InputCore core; core.setSampleRate(fs); core.applyDefaults(); core.loadSamples();
        set(core, P::SAMPLER_GAIN, 0.f); set(core, P::SIREN_VOLUME, 0.f);
        // Protection OFF on BOTH outputs so a limiter's own gain movement cannot mask
        // a step (or manufacture one).
        set(core, P::MASTER_OUT_LIM_ENABLED, 0.f); set(core, P::MASTER_OUT_CLIP_ENABLED, 0.f);
        set(core, P::BOOTH_OUT_LIM_ENABLED,  0.f); set(core, P::BOOTH_OUT_CLIP_ENABLED,  0.f);
        set(core, P::MASTER_GAIN, UNITY); set(core, P::BOOTH_GAIN, UNITY);

        float aL[BLOCK],aR[BLOCK],bL[BLOCK]={0},bR[BLOCK]={0},c[BLOCK]={0},d[BLOCK]={0};
        float rAL[BLOCK]={0},rAR[BLOCK]={0},rBL[BLOCK]={0},rBR[BLOCK]={0};
        float busL[BLOCK],busR[BLOCK]; float* bus[2]={busL,busR};
        float sAL[BLOCK],sAR[BLOCK],sBL[BLOCK],sBR[BLOCK];
        float mL[BLOCK],mR[BLOCK],tL[BLOCK],tR[BLOCK];
        unsigned phase = 0;
        float prevML = 0.f, prevMR = 0.f, prevTL = 0.f, prevTR = 0.f;
        float jumpML = 0.f, jumpMR = 0.f, jumpTL = 0.f, jumpTR = 0.f;
        float tailPeak = 0.f;                 // level over the LAST 100 blocks
        bool measuring = false;
        for (unsigned blk=0; blk<1600; ++blk){
            // unity -> hard mute, on both outputs at once.
            if (blk == 1200) { set(core, P::MASTER_GAIN, 0.f); set(core, P::BOOTH_GAIN, 0.f); measuring = true; }
            for (unsigned i=0;i<BLOCK;++i,++phase){
                const float s = 0.5f*std::sin(2.f*float(M_PI)*110.f*float(phase)/fs);
                aL[i]=aR[i]=s;
            }
            core.process(aL,aR,bL,bR,c,d,bus, rAL,rAR,rBL,rBR, sAL,sAR,sBL,sBR,
                         mL,mR,tL,tR, BLOCK);
            if (measuring) {
                for (unsigned i=0;i<BLOCK;++i){
                    jumpML = std::max(jumpML, std::fabs(mL[i]-prevML)); prevML = mL[i];
                    jumpMR = std::max(jumpMR, std::fabs(mR[i]-prevMR)); prevMR = mR[i];
                    jumpTL = std::max(jumpTL, std::fabs(tL[i]-prevTL)); prevTL = tL[i];
                    jumpTR = std::max(jumpTR, std::fabs(tR[i]-prevTR)); prevTR = tR[i];
                }
            } else {
                prevML = mL[BLOCK-1]; prevMR = mR[BLOCK-1];
                prevTL = tL[BLOCK-1]; prevTR = tR[BLOCK-1];
            }
            if (blk >= 1500)
                tailPeak = std::max(std::max(tailPeak, blockPeak(mL,BLOCK)),
                                    std::max(blockPeak(mR,BLOCK),
                                             std::max(blockPeak(tL,BLOCK), blockPeak(tR,BLOCK))));
        }
        // A 110 Hz sine of amplitude ~0.5 at 48 kHz slews at most
        // 2*pi*110*0.5/48000 = 0.0072 per sample. The threshold is deliberately
        // close to that: the old 0.05 bound was ~7x the natural slew and would have
        // passed a glide shortened to 0.5 ms, or removed entirely.
        std::printf("  [dbg] max sample-to-sample jump: master %.6f/%.6f  booth %.6f/%.6f\n",
                    jumpML, jumpMR, jumpTL, jumpTR);
        std::printf("  [dbg] peak over the last 100 blocks (expect exactly 0): %.9f\n", tailPeak);
        check("AC7: master L gain sweep produces no waveform step", jumpML < 0.012f);
        check("AC7: master R gain sweep produces no waveform step", jumpMR < 0.012f);
        check("AC7: booth  L gain sweep produces no waveform step", jumpTL < 0.012f);
        check("AC7: booth  R gain sweep produces no waveform step", jumpTR < 0.012f);
        // THE ANTI-VACUITY ASSERTION. Without this, a no-op gain passes everything
        // above. norm 0 is an EXACT hard mute (AC3), so the tail must be exactly 0 —
        // which also proves the relative snap in stage() actually terminates.
        check("AC7: the sweep really reached hard mute (else the glide checks are vacuous)",
              tailPeak == 0.f);
    }

    std::printf("=== %s (%u failures) ===\n", failures?"FAILURES":"ALL PASS", failures);
    return failures ? 1 : 0;
}
