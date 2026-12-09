// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// native_meter_slots_test — story 1.4 AC9 + AC14 meter coverage.
//
// WHY THIS FILE EXISTS (story-1.4 second code review, 2026-07-20):
// slots 9, 10, 11 and 12 were all added by story 1.4 and NOTHING asserted them.
// A publish() writing {peakL, peakR, GR} in the wrong order, or claiming the wrong
// slot index, passed the entire suite. AD-5 makes the slot map a single source of
// truth mirrored in meters.ts and project-context.md — but a mirror is only worth
// something if one side is pinned by a test.
//
// It also closes the FXB_SEND_* hole: before this file, `native_stereo_sends_test`
// touched only FXA_SEND_LIM_ENABLED / FXA_SEND_CLIP_ENABLED, so seven FX B params,
// a whole nx::MasterLimiter instance and slot 12 were unasserted. Fourteen
// near-identical setParam lines with no test is exactly where a transposed
// fxASendLim_/fxBSendLim_ hides.
//
// WHAT IT PINS
//   1. Slot INDICES: 9 = master out, 10 = booth out, 11 = fxA send, 12 = fxB send.
//   2. Slot LAYOUT: values[0] = peak L, [1] = peak R, [2] = gain reduction dB.
//      Pinned by driving L and R to DELIBERATELY DIFFERENT levels — a transposition
//      is invisible against a correlated stereo signal, which is how the 1.2/1.3
//      tests missed theirs.
//   3. Slot 7 keeps its OWN, different layout ([0] = GR, [1..2] = peaks) — the
//      asymmetry readers keep tripping over.
//   4. Per-instance param ROUTING: setting a threshold on ONE stage must move that
//      stage's GR and leave the other three alone.
//
// Host-only: the real MeterShmWriter compiles under __unix__ (the crossbuild runs
// in a Linux container), so the engine genuinely publishes and we read the segment
// back. Uses a private segment name via NEXUS_METERS_NAME so a live engine on the
// same box is never touched.
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <cstring>
#include <string>
#include <fcntl.h>
#include <unistd.h>
#include <sys/mman.h>

#include "../../native-preamp/InputCore.h"
#include "../../native-preamp/dsp/MeterShm.hpp"

using P = ParamId;

static unsigned failures = 0;
static void check(const char* what, bool ok) {
    std::printf("  [%s] %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) ++failures;
}

static void set(InputCore& c, P id, float v) { c.setParam(id, v); }

static const unsigned BLOCK = 32;

// ── Reader side ──────────────────────────────────────────────────────────────
struct MeterReader {
    void* base = nullptr;
    bool map(const char* name) {
        const int fd = ::shm_open(name, O_RDONLY, 0666);
        if (fd < 0) return false;
        base = ::mmap(nullptr, nxmeter::kSegmentSize, PROT_READ, MAP_SHARED, fd, 0);
        ::close(fd);
        return base != MAP_FAILED && base != nullptr;
    }
    const nxmeter::Slot& slot(unsigned i) const {
        auto* h = static_cast<const nxmeter::Header*>(base);
        return reinterpret_cast<const nxmeter::Slot*>(h + 1)[i];
    }
    bool claimed(unsigned i) const { return (slot(i).flags & nxmeter::kFlagClaimed) != 0; }
    float v(unsigned i, unsigned k) const { return slot(i).values[k]; }
    uint32_t counter(unsigned i) const { return slot(i).frame_counter; }
};

// Slot constants — these MUST match webapp/frontend/src/lib/meters.ts (AD-5).
// Written as literals on purpose: importing them from the engine would make the
// test agree with whatever the engine does, which is not a test.
static const unsigned SLOT_MASTER_BUS = 7;
static const unsigned SLOT_MASTER_OUT = 9;
static const unsigned SLOT_BOOTH_OUT  = 10;
static const unsigned SLOT_FXA_SEND   = 11;
static const unsigned SLOT_FXB_SEND   = 12;

int main() {
    // Private segment, so this never disturbs a running engine.
    const std::string segName = "/nexus-meters-test-" + std::to_string(::getpid());
    ::setenv(nxmeter::kNameEnvVar, segName.c_str(), 1);

    const float fs = 48000.f;
    InputCore core; core.setSampleRate(fs); core.applyDefaults(); core.loadSamples();
    set(core, P::SAMPLER_GAIN, 0.f); set(core, P::SIREN_VOLUME, 0.f);

    // Route input A to the dry/moses bus so the master bus actually carries program,
    // and to BOTH FX sends so slots 11/12 see signal.
    //
    // LEVELS MATTER HERE. toMasterLimThreshLin maps norm 0..1 to -12..0 dB, so the
    // LOWEST selectable threshold is 0.251 linear. The routing check below lowers one
    // stage to norm 0 and leaves the others at their default (norm 0.916667 = -1 dB =
    // 0.891 linear), so each stage's level must land in the window (0.251, 0.891):
    // above the minimum threshold so the target limits, below the default so the
    // others do not. Sends and output gains are pushed accordingly — at the natural
    // level (~0.13/0.19) nothing limits at all and the whole check reads as a pass
    // for the wrong reason.
    set(core, P::SENDS_A_G5, 0.8333333f);   // dry/moses, 0 dB
    set(core, P::SENDS_A_G6, 1.f);          // FX A send, boosted into the window
    set(core, P::SENDS_A_G7, 1.f);          // FX B send, boosted into the window
    set(core, P::MASTER_GAIN, 1.f);         // +12 dB -> master out into the window
    set(core, P::BOOTH_GAIN,  1.f);         // +12 dB -> booth out into the window

    float aL[BLOCK],aR[BLOCK],bL[BLOCK]={0},bR[BLOCK]={0},c[BLOCK]={0},d[BLOCK]={0};
    float rAL[BLOCK]={0},rAR[BLOCK]={0},rBL[BLOCK]={0},rBR[BLOCK]={0};
    float busL[BLOCK],busR[BLOCK]; float* bus[2]={busL,busR};
    float sAL[BLOCK],sAR[BLOCK],sBL[BLOCK],sBR[BLOCK];
    float mL[BLOCK],mR[BLOCK],tL[BLOCK],tR[BLOCK];

    // L and R at DELIBERATELY different levels. This is the whole point: against a
    // correlated signal, peakL/peakR transposition is undetectable.
    const float AMP_L = 0.60f, AMP_R = 0.20f;
    unsigned phase = 0;
    auto drive = [&](unsigned blocks){
        for (unsigned blk=0; blk<blocks; ++blk){
            for (unsigned i=0;i<BLOCK;++i,++phase){
                const float ph = 2.f*float(M_PI)*220.f*float(phase)/fs;
                aL[i] = AMP_L*std::sin(ph);
                aR[i] = AMP_R*std::sin(ph);
            }
            core.process(aL,aR,bL,bR,c,d,bus, rAL,rAR,rBL,rBR, sAL,sAR,sBL,sBR,
                         mL,mR,tL,tR, BLOCK);
        }
    };

    // Warm on silence first — the send smoothers need ~3900 blocks to snap (the #1
    // source of flaky tests here, per Task 8).
    for (unsigned i=0;i<BLOCK;++i){ aL[i]=aR[i]=0.f; }
    for (unsigned blk=0; blk<6000; ++blk)
        core.process(aL,aR,bL,bR,c,d,bus, rAL,rAR,rBL,rBR, sAL,sAR,sBL,sBR,
                     mL,mR,tL,tR, BLOCK);
    drive(200);

    MeterReader rd;
    if (!rd.map(segName.c_str())) {
        std::printf("  [SKIP] meter shm segment '%s' not mappable on this host\n", segName.c_str());
        std::printf("=== SKIPPED (meter shm unavailable) ===\n");
        return 0;
    }

    // ── 1. The four story-1.4 slots are claimed at the expected indices ───────
    std::printf("=== AC9/AC14: slot indices ===\n");
    check("slot 9 (master out) is claimed",  rd.claimed(SLOT_MASTER_OUT));
    check("slot 10 (booth out) is claimed",  rd.claimed(SLOT_BOOTH_OUT));
    check("slot 11 (fxA send) is claimed",   rd.claimed(SLOT_FXA_SEND));
    check("slot 12 (fxB send) is claimed",   rd.claimed(SLOT_FXB_SEND));
    // Slots 13-16 = Larsen killer C/D/A/B (story 2.2; A/B added 2026-07-24). The
    // boundary this guard pins moved with them — slot 17 is the next unclaimed one.
    check("slot 13 (larsen C) is claimed",     rd.claimed(13));
    check("slot 14 (larsen D) is claimed",     rd.claimed(14));
    check("slot 15 (larsen A) is claimed",     rd.claimed(15));
    check("slot 16 (larsen B) is claimed",     rd.claimed(16));
    check("slot 17 is NOT claimed (nothing crept past the map)", !rd.claimed(17));

    // ── 2. Layout: values[0]=peakL, [1]=peakR, [2]=GR dB ─────────────────────
    // L is driven 3x hotter than R, so [0] > [1] pins the order.
    std::printf("=== AC9: slot layout (peak L, peak R, GR dB) ===\n");
    for (auto s : {SLOT_MASTER_OUT, SLOT_BOOTH_OUT, SLOT_FXA_SEND, SLOT_FXB_SEND}) {
        char msg[128];
        std::printf("  [dbg] slot %u: [0]=%.6f [1]=%.6f [2]=%.6f\n",
                    s, rd.v(s,0), rd.v(s,1), rd.v(s,2));
        std::snprintf(msg, sizeof msg, "slot %u values[0] (peak L) > values[1] (peak R), not transposed", s);
        check(msg, rd.v(s,0) > rd.v(s,1) * 1.5f);
        std::snprintf(msg, sizeof msg, "slot %u values[0] tracks the L amplitude", s);
        check(msg, rd.v(s,0) > 0.05f);
        std::snprintf(msg, sizeof msg, "slot %u values[2] (GR dB) is a magnitude >= 0", s);
        check(msg, rd.v(s,2) >= 0.f && rd.v(s,2) < 100.f);
        std::snprintf(msg, sizeof msg, "slot %u is actually being published (counter moved)", s);
        check(msg, rd.counter(s) > 0);
    }

    // ── 3. Slot 7 has a DIFFERENT layout and must not be "harmonised" ────────
    std::printf("=== AC9: slot 7 keeps its own layout ([0]=GR, [1..2]=peaks) ===\n");
    std::printf("  [dbg] slot 7: [0]=%.6f [1]=%.6f [2]=%.6f [3]=%.6f\n",
                rd.v(7,0), rd.v(7,1), rd.v(7,2), rd.v(7,3));
    check("slot 7 values[1] (peak L) > values[2] (peak R)", rd.v(SLOT_MASTER_BUS,1) > rd.v(SLOT_MASTER_BUS,2) * 1.5f);
    check("slot 7 values[0] is GR dB (magnitude >= 0)",     rd.v(SLOT_MASTER_BUS,0) >= 0.f);
    check("slot 7 values[3] (soft-clip bite) is a 0..1 ratio",
          rd.v(SLOT_MASTER_BUS,3) >= 0.f && rd.v(SLOT_MASTER_BUS,3) <= 1.f);

    // ── 4. Per-instance param routing ────────────────────────────────────────
    // Slam ONE stage's threshold to minimum and drive hard. That stage's GR must
    // rise; the other three must not. This is what catches a transposed
    // masterOutLim_/boothOutLim_ or fxASendLim_/fxBSendLim_ in setParam().
    std::printf("=== AC14: each *_LIM_THRESHOLD reaches its OWN instance ===\n");
    struct Stage { const char* name; unsigned slot; P thresh; };
    const Stage stages[] = {
        {"master out", SLOT_MASTER_OUT, P::MASTER_OUT_LIM_THRESHOLD},
        {"booth out",  SLOT_BOOTH_OUT,  P::BOOTH_OUT_LIM_THRESHOLD},
        {"fxA send",   SLOT_FXA_SEND,   P::FXA_SEND_LIM_THRESHOLD},
        {"fxB send",   SLOT_FXB_SEND,   P::FXB_SEND_LIM_THRESHOLD},
    };
    for (const auto& target : stages) {
        // Reset every threshold to default, settle, then lower only the target's.
        for (const auto& s : stages) set(core, s.thresh, InputCore::defaultNorm(s.thresh));
        drive(120);
        set(core, target.thresh, 0.f);          // lowest threshold => most limiting
        drive(120);

        char msg[160];
        std::printf("  [dbg] target=%s -> GR: mst=%.3f bth=%.3f fxA=%.3f fxB=%.3f\n",
                    target.name, rd.v(SLOT_MASTER_OUT,2), rd.v(SLOT_BOOTH_OUT,2),
                    rd.v(SLOT_FXA_SEND,2), rd.v(SLOT_FXB_SEND,2));
        std::snprintf(msg, sizeof msg, "lowering %s threshold raises ITS gain reduction", target.name);
        check(msg, rd.v(target.slot, 2) > 0.5f);
        for (const auto& other : stages) {
            if (other.slot == target.slot) continue;
            std::snprintf(msg, sizeof msg, "  ... and leaves %s alone (no cross-wiring)", other.name);
            check(msg, rd.v(other.slot, 2) < 0.5f);
        }
    }

    ::shm_unlink(segName.c_str());
    std::printf("=== %s (%u failures) ===\n", failures ? "FAILURES" : "ALL PASS", failures);
    return failures ? 1 : 0;
}
