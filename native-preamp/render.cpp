// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#include <Bela.h>
#include <cstdlib>
#include <cstdint>
#include <sys/mman.h>
#include "Config.h"
#include "InputCore.h"
#include "ControlServer.h"
#include "SurfaceLink.h"
#include "AudioCapture.h"           // master out -> /dev/shm WAV, on request (listening without a cable)
#include "AudioInject.h"            // /dev/shm WAV -> inputs A-D, on request (soak/listen without a source)
#include "host/AudioCallbackContract.h"   // the host-agnostic seam (Story 7.1)
static InputCore    gCore;
static ControlServer gCtrl;
static nxsurface::SurfaceLink gSurface;
static nxcapture::AudioCapture gCapture;
static nxinject::AudioInject gInject;
static unsigned gBlocks = 0;

// ── Underrun instrumentation (Option A, 2026-07-02 design note) ───────────────
// RT-safe: register reads only (cntvct_el0 / cntfrq_el0 — no vDSO, no syscall,
// same idiom as the fpcr read below), rt_printf ONLY on an underrun edge (rare).
// Answers: WHEN (which block / wall-time) + WHY (render() duration vs the ~363 µs
// budget at -p16/44.1k: short dt = bus stall / not our compute; dt near/over
// budget = our DSP load).
#if defined(__aarch64__)
static inline uint64_t rt_cyc(){ uint64_t v; asm volatile("mrs %0, cntvct_el0":"=r"(v)); return v; }
#else
static inline uint64_t rt_cyc(){ return 0; }
#endif
static uint64_t gTimerFreq = 0;   // ticks/s (cntfrq_el0), read once in setup()
static uint64_t gMaxUs     = 0;   // worst-case render() duration seen so far
static unsigned gLastUR    = 0;   // last observed ctx->underrunCount (edge detect)

// Channel-bounded audioRead/audioWrite: degrade to 0 / no-op on a mismatched
// audio config (fewer hardware channels than the Config.h map expects) instead
// of an out-of-range access. Cheap compare, RT-safe (Story 1.2 AC 6; also guards
// the Story-1.1 aR/bR reads).
static inline float readCh(BelaContext* ctx, unsigned n, unsigned ch) {
    return ch < ctx->audioInChannels ? audioRead(ctx, n, ch) : 0.f;
}
static inline void writeCh(BelaContext* ctx, unsigned n, unsigned ch, float v) {
    if (ch < ctx->audioOutChannels) audioWrite(ctx, n, ch, v);
}
// Bela's weak hook, called by Bela_defaultSettings() before the command line is parsed. On EVL, Bela POLLS the PRU
// every period/4 (90.7 us at -p16): a ready block could wait that long before render(). High-performance mode polls
// every period/16 on the dedicated audio core: all features on, 7-13 underruns per 10 min -> 0 (CLAUDE.md, 2026-12-07).
// Set here, not in a launch script, so every way of starting the engine gets it.
void Bela_userSettings(BelaInitSettings* settings) { settings->highPerformanceMode = 1; }

bool setup(BelaContext* ctx, void*) {
    // Pin all pages resident (current + future allocations) so the RT audio thread
    // never takes a page fault / first-touch DRAM stall. Kills the boot-transient
    // underrun (measured: a ~658 µs cold-start render() spike in the first ~100
    // blocks, dt<<budget elsewhere). Called first so MCL_FUTURE also covers the
    // sample-buffer allocations in loadSamples(). Needs RLIMIT_MEMLOCK headroom
    // (root on the device); non-fatal if it fails.
    if (mlockall(MCL_CURRENT | MCL_FUTURE) != 0)
        rt_printf("native-preamp: WARNING — mlockall failed (RLIMIT_MEMLOCK?); boot underrun may persist\n");
#if defined(__aarch64__)
    asm volatile("mrs %0, cntfrq_el0" : "=r"(gTimerFreq));   // generic-timer ticks/s
#endif
    // Analog input gain of the Gem Multi's two TLV320ADC3140 (Bela channels 2-5 and 6-9) set to 0 dB
    // (Leo, 2026-11-10). Bela applies DEFAULT_PGA_GAIN = +16 dB to every input at start-up, which puts
    // the ADC's 2 Vrms differential full scale (+8.2 dBu, ADC_FSCALE = 00) at -7.8 dBu on its pins; the
    // line-level input boards are sized for 0 dB. Channels 0-1 (AIC3106: headphone/aux pair) keep +16 dB.
    // setup() runs after initCodec() and the default gains, and before startAudio(), which rewrites the
    // stored gain: the official API, never a direct I2C write.
    if (ctx->audioInChannels >= 10) {
        int failed = 0;
        for (int ch = 2; ch <= 9; ++ch)
            if (Bela_setAudioInputGain(ch, 0.f) != 0) ++failed;
        rt_printf("native-preamp: ADC3140 input gain 0 dB on channels 2-9 (%d failed)\n", failed);
    } else {
        rt_printf("native-preamp: %u input channels, ADC3140 gain left as is\n", ctx->audioInChannels);
    }
    gCore.setSampleRate(ctx->audioSampleRate);
    gCore.applyDefaults();
    // Load SampleTower samples ISO to the VST plugin (non-RT, setup-time only).
    // Missing config/files are silently ignored — sampler stays idle, no crash.
    gCore.loadSamples();
    const int loaded = gCore.slotsLoaded();
    rt_printf("native-preamp: SampleTower slots loaded=%d\n", loaded);
    // Phase 3 Task 2: start the localhost control receiver on a non-RT thread.
    // The socket thread is the single producer into gCore's SPSC param queue;
    // render() (audio RT thread) is the single consumer via drainParams().
    if (!gCtrl.start(gCore))
        rt_printf("native-preamp: WARNING — ControlServer failed to start\n");
    // The control surface over I2C: its own non-RT thread, its own SPSC. Absent hardware is not an
    // error, and NEXUS_SURFACE_I2C=off keeps the thread from starting at all.
    {
        nxsurface::SurfaceHooks hooks;
        hooks.ctx  = &gCore;
        hooks.push = [](void* c, uint16_t id, float v) { return static_cast<InputCore*>(c)->pushParamSurface(ParamMsg{id, v}); };
        hooks.read = [](void* c, uint16_t id) { return static_cast<InputCore*>(c)->paramNorm(static_cast<ParamId>(id)); };
        gSurface.start(hooks);
    }
    gCapture.start((unsigned) ctx->audioSampleRate);
    gInject.start((unsigned) ctx->audioSampleRate);
    // Env-gated soak stress: if NATIVE_SOAK_STRESS is set, trigger one looping
    // voice per loaded slot so the sampler renders all voices during the soak.
    // Voices sustain indefinitely because slots are configured with loop:true.
    // This is a host/test affordance only — never call noteOn() from process().
    if (std::getenv("NATIVE_SOAK_STRESS") && loaded > 0) {
        for (int n = 0; n < loaded; ++n)
            gCore.debugNoteOn(st::Sampler::kBaseNote + n);
        rt_printf("native-preamp: SOAK_STRESS: triggered %d looping sampler voices (notes %d..%d)\n",
                  loaded, st::Sampler::kBaseNote, st::Sampler::kBaseNote + loaded - 1);
    }
    // Warm the DSP working set + CPU caches before audio goes live: run process()
    // on silence for a stretch. mlockall guarantees residency; this additionally
    // warms caches/branch predictors and settles smoothed-param ramps, so the
    // first real blocks meet their deadline instead of taking the cold-start spike.
    // Pre-audio, non-RT — advances only silence (delay lines stay ~0, no artifact).
    {
        float waL[InputCore::kMaxBlock]={0}, waR[InputCore::kMaxBlock]={0},
              wbL[InputCore::kMaxBlock]={0}, wbR[InputCore::kMaxBlock]={0},
              wc[InputCore::kMaxBlock]={0},  wd[InputCore::kMaxBlock]={0},
              wl[InputCore::kMaxBlock], wr[InputCore::kMaxBlock];
        float*       wout[2] = { wl, wr };
        for (int i = 0; i < 256; ++i)
            gCore.process(waL, waR, wbL, wbR, wc, wd, wout, InputCore::kMaxBlock);
        rt_printf("native-preamp: warmup done (256 silent blocks, pages locked)\n");
    }
#ifdef ENGINE_SIREN_OFFCORE
    // Last, once the engine is warm: the worker fills the ring before the first audio block.
    if (!nxsiren::startWorker(gCore.sirenLink(), ctx->audioSampleRate))
        rt_printf("native-preamp: WARNING: siren worker failed to start\n");
#endif
    return true;
}
void render(BelaContext* ctx, void*) {
    // Whole-callback timing (2026-12-07): `us` below only times the engine, not the gather/scatter nor the
    // wakeup. gap = time since the previous render() entry (period 363 us at -p16: more = late wakeup),
    // rUs = this whole render() call. Logged per window and, for the blocks around an underrun edge, per block.
    static uint64_t sPrevEntry = 0;
    const uint64_t tEntry = rt_cyc();
    const uint64_t gapUs = (gTimerFreq && sPrevEntry) ? (tEntry - sPrevEntry) * 1000000ull / gTimerFreq : 0;
    sPrevEntry = tEntry;
    // Arm flush-to-zero (FPCR.FZ, bit 24) once on the audio thread: the freeverb
    // and other feedback tails decay into denormals, which are microcoded (very
    // slow) on the Cortex-A53. FZ must be set on THIS thread (per-context), and
    // the freeverb's own undenormalise macro is compiled out — so do it here.
#if defined(__aarch64__)
    static bool fzArmed = false;
    if (!fzArmed) {
        uint64_t fpcr; asm volatile("mrs %0, fpcr" : "=r"(fpcr));
        asm volatile("msr fpcr, %0" :: "r"(fpcr | (1ull << 24)));
        fzArmed = true;
    }
#endif
    // Clamp to kMaxBlock: all stack buffers below are fixed [kMaxBlock] arrays.
    // The deploy convention is -p16 (F=16), so this never fires in practice; it is
    // a defensive guard against a >128-frame block size overflowing the RT stack
    // (robust regardless of NDEBUG — unlike the assert in InputCore::process).
    const unsigned F = ctx->audioFrames > InputCore::kMaxBlock
                           ? InputCore::kMaxBlock : ctx->audioFrames;
    // Channel roles live in Config.h (8-in/8-out map, 2026-11-10). All reads/writes
    // go through readCh/writeCh so a mismatched audio config degrades to silence.
    float aL[InputCore::kMaxBlock], aR[InputCore::kMaxBlock];
    float bL[InputCore::kMaxBlock], bR[InputCore::kMaxBlock];
    float c[InputCore::kMaxBlock],  d[InputCore::kMaxBlock];
    float l[InputCore::kMaxBlock], r[InputCore::kMaxBlock];
    // FX A/B external loops (Story 1.2): mono returns ← IN 8, 9 (each feeds both sides);
    // the engine fills the stereo send buses → OUT 6/7 and OUT 8 (B folded to mono).
    float fxaRetL[InputCore::kMaxBlock], fxaRetR[InputCore::kMaxBlock];
    float fxbRetL[InputCore::kMaxBlock], fxbRetR[InputCore::kMaxBlock];
    float fxaSendL[InputCore::kMaxBlock], fxaSendR[InputCore::kMaxBlock];
    float fxbSendL[InputCore::kMaxBlock], fxbSendR[InputCore::kMaxBlock];
    // Output stage (Story 1.4): l/r above is now the internal BUS; these two pairs
    // are the actual hardware outputs, each at its own gain behind its own limiter.
    float masterOutL[InputCore::kMaxBlock], masterOutR[InputCore::kMaxBlock];
    float boothOutL[InputCore::kMaxBlock],  boothOutR[InputCore::kMaxBlock];
    for (unsigned n=0;n<F;++n){ aL[n]=readCh(ctx,n,cfg::kInA[0]); aR[n]=readCh(ctx,n,cfg::kInA[1]);
                                bL[n]=readCh(ctx,n,cfg::kInB[0]); bR[n]=readCh(ctx,n,cfg::kInB[1]);
                                c[n]=readCh(ctx,n,cfg::kInC);     d[n]=readCh(ctx,n,cfg::kInD);
                                fxaRetL[n]=readCh(ctx,n,cfg::kFxaReturnIn[0]); fxaRetR[n]=readCh(ctx,n,cfg::kFxaReturnIn[1]);
                                fxbRetL[n]=readCh(ctx,n,cfg::kFxbReturnIn[0]); fxbRetR[n]=readCh(ctx,n,cfg::kFxbReturnIn[1]); }
    { float* const inj[6] = {aL, aR, bL, bR, c, d}; gInject.add(inj, F); }   // test signal, off unless requested
    // The per-block engine step now goes through the host-agnostic seam
    // (native-preamp/host/AudioCallbackContract.h). The gather above and the scatter
    // below are Bela-specific and stay here; the seam is the platform-free bit both
    // hosts share. processEngineBlock() is a noexcept forwarding inline over the exact
    // 20-arg InputCore::process() call this used to make — populating these trivial
    // local structs and calling it compiles (at -O2, SROA) to the same code, so the
    // hot loop is unchanged (Story 7.1 AC2). RT logging (the rt_cyc timing + the
    // underrun-edge rt_printf below) is the Bela-side logging hook; the FPCR-FZ arm at
    // the top of render() is the Bela-side denormal hook — both stay host-side.
    nxhost::EngineInputs in;
    in.aL = aL; in.aR = aR; in.bL = bL; in.bR = bR; in.c = c; in.d = d;
    in.fxARetL = fxaRetL; in.fxARetR = fxaRetR; in.fxBRetL = fxbRetL; in.fxBRetR = fxbRetR;
    nxhost::EngineOutputs out;
    out.busL = l; out.busR = r;
    out.fxASendL = fxaSendL; out.fxASendR = fxaSendR;
    out.fxBSendL = fxbSendL; out.fxBSendR = fxbSendR;
    out.masterOutL = masterOutL; out.masterOutR = masterOutR;
    out.boothOutL  = boothOutL;  out.boothOutR  = boothOutR;
    const uint64_t t0 = rt_cyc();
    nxhost::processEngineBlock(gCore, in, out, F);
    const uint64_t us = gTimerFreq ? (rt_cyc() - t0) * 1000000ull / gTimerFreq : 0;
    if (us > gMaxUs) gMaxUs = us;
    // Master and Booth come from the output stage (Story 1.4), NOT from l/r — those
    // are the internal bus now. The sub carries nothing yet but must still be written:
    // an unwritten Bela output channel emits whatever the buffer last held. OUT 0/1
    // mirror the master (Gem headphone jack); the FX B send is folded to mono.
    for (unsigned n=0;n<F;++n){ writeCh(ctx,n,cfg::kOutL,masterOutL[n]); writeCh(ctx,n,cfg::kOutR,masterOutR[n]);
                                writeCh(ctx,n,cfg::kMasterMirrorOut[0],masterOutL[n]); writeCh(ctx,n,cfg::kMasterMirrorOut[1],masterOutR[n]);
                                writeCh(ctx,n,cfg::kBoothOut[0],boothOutL[n]); writeCh(ctx,n,cfg::kBoothOut[1],boothOutR[n]);
                                writeCh(ctx,n,cfg::kSubOut,0.f);
                                writeCh(ctx,n,cfg::kFxaSendOut[0],fxaSendL[n]); writeCh(ctx,n,cfg::kFxaSendOut[1],fxaSendR[n]);
                                writeCh(ctx,n,cfg::kFxbSendMono,0.5f*(fxbSendL[n]+fxbSendR[n])); }
    gCapture.push(masterOutL, masterOutR, F);
    ++gBlocks;
    // Underrun edge: Bela bumped underrunCount on ~this block. Log the exact block,
    // wall-time, this block's render() dt, and the running WCET. dt << budget (363 µs
    // @ -p16/44.1k) => bus/scheduler stall, not our compute; dt near/over => our DSP.
    const uint64_t rUs = gTimerFreq ? (rt_cyc() - tEntry) * 1000000ull / gTimerFreq : 0;
    static uint64_t sPrevUs = 0, sPrevRUs = 0, sPrevGap = 0, sWinRUs = 0, sWinGap = 0;
    if (rUs > sWinRUs) sWinRUs = rUs;
    if (gapUs > sWinGap) sWinGap = gapUs;
    if (ctx->underrunCount != gLastUR) {
        rt_printf("UNDERRUN blk=%u t=%.3fs dt=%lluus max=%lluus dUR=%u rdt=%lluus gap=%lluus prev_dt=%lluus prev_rdt=%lluus prev_gap=%lluus\n",
                  gBlocks, gBlocks * (double)F / ctx->audioSampleRate,
                  (unsigned long long)us, (unsigned long long)gMaxUs,
                  ctx->underrunCount - gLastUR, (unsigned long long)rUs, (unsigned long long)gapUs,
                  (unsigned long long)sPrevUs, (unsigned long long)sPrevRUs, (unsigned long long)sPrevGap);
        gLastUR = ctx->underrunCount;
    }
    sPrevUs = us; sPrevRUs = rUs; sPrevGap = gapUs;
#ifdef ENGINE_SIREN_OFFCORE
    // The siren's own failures, and the worst block of THIS window: maxUs keeps the startup spike forever.
    static uint64_t sWinMax = 0;
    if (us > sWinMax) sWinMax = us;
    if (gBlocks % 1000 == 0) {
        rt_printf("underrunCount=%u blocks=%u maxUs=%llu winMaxUs=%llu sirenUnderruns=%u winRenderUs=%llu winGapUs=%llu\n",
                  ctx->underrunCount, gBlocks, (unsigned long long)gMaxUs, (unsigned long long)sWinMax,
                  gCore.sirenLink().underruns(), (unsigned long long)sWinRUs, (unsigned long long)sWinGap);
        sWinMax = 0; sWinRUs = 0; sWinGap = 0;
    }
#else
    if (gBlocks % 1000 == 0)
        rt_printf("underrunCount=%u blocks=%u maxUs=%llu\n",
                  ctx->underrunCount, gBlocks, (unsigned long long)gMaxUs);
#endif
}
void cleanup(BelaContext* ctx, void*) {
    // Stop the control server before tearing down the engine.
    // stop() closes the socket and joins the receiver thread — safe here because
    // render() has already been stopped by Bela before cleanup() is called.
    gCapture.stop();
    gInject.stop();
    gSurface.stop();
    gCtrl.stop();
#ifdef ENGINE_SIREN_OFFCORE
    nxsiren::stopWorker();
    rt_printf("FINAL sirenUnderruns=%u\n", gCore.sirenLink().underruns());
#endif
    rt_printf("FINAL underrunCount=%u\n", ctx->underrunCount);
}
