// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// native_output_map_test — pins the Gem Multi OUTPUT channel assignment (Config.h).
//
// WHY THIS FILE EXISTS (deferred item, story-1.4 code review, 2026-07-20):
// kBoothOut / kSubOut / kFxaSendOut / kFxbSendMono are written ONLY in render.cpp, and no
// tools/regression/native_*.cpp includes render.cpp (they all drive InputCore::process
// directly, and render.cpp is the one <Bela.h> TU). So a transposition of
// kBoothOut[0]/[1], or the AC8 kSubOut zeroing silently losing its channel, would
// pass the ENTIRE host suite and only surface by physically probing the DAC jacks.
//
// This is the cheap host backstop the review asked for: it does not exercise render()
// (it can't, off-device), it pins the cfg:: CONSTANTS that render() indexes. The
// invariant is that the five stereo output stages PARTITION the 10 DAC channels —
// every channel 0..9 driven exactly once, none twice, none skipped. A transposition
// breaks distinctness or coverage; a dropped stage breaks coverage.
#include <cstdio>
#include "../../native-preamp/Config.h"

static unsigned failures = 0;
static void check(const char* what, bool ok) {
    std::printf("  [%s] %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) ++failures;
}

int main() {
    std::printf("=== native_output_map_test ===\n");

    // 1. Exact assignments (0-based ENGINE indices, per Config.h header).
    // 8-in/8-out role map (Leo, 2026-11-10): roles on device 2..9, OUT 0/1 mirror the master.
    check("booth = OUT 2,3",       cfg::kBoothOut[0] == 2 && cfg::kBoothOut[1] == 3);
    check("master L = OUT 4",      cfg::kOutL == 4);
    check("master R = OUT 5",      cfg::kOutR == 5);
    check("fxA send = OUT 6,7",    cfg::kFxaSendOut[0] == 6 && cfg::kFxaSendOut[1] == 7);
    check("fxB send mono = OUT 8", cfg::kFxbSendMono == 8);
    check("sub (zeroed) = OUT 9",  cfg::kSubOut == 9);
    check("master mirror = OUT 0,1", cfg::kMasterMirrorOut[0] == 0 && cfg::kMasterMirrorOut[1] == 1);
    check("inputs A=2,3 B=4,5 C=6 D=7", cfg::kInA[0] == 2 && cfg::kInA[1] == 3 && cfg::kInB[0] == 4
                                       && cfg::kInB[1] == 5 && cfg::kInC == 6 && cfg::kInD == 7);
    check("mono returns: A=IN 8 both sides, B=IN 9 both sides",
          cfg::kFxaReturnIn[0] == 8 && cfg::kFxaReturnIn[1] == 8
          && cfg::kFxbReturnIn[0] == 9 && cfg::kFxbReturnIn[1] == 9);

    // 2. The writes render() makes PARTITION {0..9}: each DAC channel written exactly once.
    //    (Catches a transposition that keeps every value in range but collides two
    //    stages onto the same jack, or drops a channel entirely.)
    int seen[10] = {0};
    const unsigned outs[10] = {
        cfg::kOutL, cfg::kOutR,
        cfg::kMasterMirrorOut[0], cfg::kMasterMirrorOut[1],
        cfg::kBoothOut[0], cfg::kBoothOut[1],
        cfg::kSubOut,
        cfg::kFxaSendOut[0], cfg::kFxaSendOut[1],
        cfg::kFxbSendMono,
    };
    bool inRange = true, noDup = true;
    for (unsigned ch : outs) {
        if (ch >= 10) { inRange = false; continue; }
        if (seen[ch]++) noDup = false;
    }
    check("all output channels in range 0..9",       inRange);
    check("no DAC channel driven by two stages",     noDup);
    bool full = true;
    for (int i = 0; i < 10; ++i) if (seen[i] != 1) full = false;
    check("every DAC channel 0..9 driven exactly once", full);

    std::printf("=== %s (%u failures) ===\n", failures ? "FAILURES" : "ALL PASS", failures);
    return failures ? 1 : 0;
}
