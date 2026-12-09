// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// The siren as the engine drives it (third_party/dubplex-siren-core behind the SIREN_* ParamIds):
// the laws the wire relies on, not the circuit, which the core's own suite covers.
//   - power off is an exact zero, and pressing TONE/SIREN alone stays silent, like the board;
//   - TRIGGER and HOLD both power it;
//   - VOLUME is a linear pot position;
//   - TONE reaches all four positions and they differ;
//   - the deprecated ids are ignored.
#include "InputCore.h"
#include <cmath>
#include <cstdio>
#include <initializer_list>
#include <memory>
#include <utility>
#include <vector>

using P = ParamId;
static int failures = 0;
static void check(const char* m, bool ok) { std::printf("  [%s] %s\n", ok ? "PASS" : "FAIL", m); if (!ok) ++failures; }

static const float kFs = 44100.f;
static const unsigned kBlock = 16;

struct Result { double rms = 0; double peak = 0; int zeroCrossings = 0; bool finite = true; };

static Result render(std::initializer_list<std::pair<P, float>> ps, float seconds = 1.5f)
{
    auto corePtr = std::make_unique<InputCore>();
    InputCore& core = *corePtr;
    const auto set = [&](P id, float v) { ParamMsg m; m.id = (uint16_t)id; m.v = v; core.pushParam(m); };
    core.setSampleRate(kFs); core.applyDefaults(); core.loadSamples();
    for (P s : {P::SENDS_A_G5,P::SENDS_B_G5,P::SENDS_C_G5,P::SENDS_D_G5}) set(s, 0.f);
    set(P::SAMPLER_GAIN, 0.f);
    for (const auto& p : ps) set(p.first, p.second);
    float aL[kBlock]={0},aR[kBlock]={0},bL[kBlock]={0},bR[kBlock]={0},c[kBlock]={0},d[kBlock]={0};
    float rAL[kBlock]={0},rAR[kBlock]={0},rBL[kBlock]={0},rBR[kBlock]={0};
    float oL[kBlock],oR[kBlock]; float* out[2]={oL,oR};
    float sAL[kBlock],sAR[kBlock],sBL[kBlock],sBR[kBlock];
    const unsigned blocks = (unsigned)(seconds * kFs / kBlock);
    Result r; double sum = 0; long n = 0; float prev = 0.f;
    for (unsigned b = 0; b < blocks; ++b) {
        core.process(aL,aR,bL,bR,c,d,out, rAL,rAR,rBL,rBR, sAL,sAR,sBL,sBR, kBlock);
        if (b < blocks / 3) continue;   // past the rail's rise
        for (unsigned i = 0; i < kBlock; ++i) {
            const float x = oL[i];
            if (!std::isfinite(x)) r.finite = false;
            sum += x * x; ++n; r.peak = std::max(r.peak, (double)std::fabs(x));
            if ((x >= 0.f) != (prev >= 0.f)) ++r.zeroCrossings;
            prev = x;
        }
    }
    r.rms = std::sqrt(sum / (double)n);
    return r;
}
static double dB(double a, double b) { return 20.0 * std::log10((a + 1e-15) / (b + 1e-15)); }

int main()
{
    std::printf("=== power ===\n");
    const Result off = render({});
    check("unpowered: exact zero", off.peak == 0.0);
    const Result btns = render({{P::SIREN_TONE_BTN,1.f},{P::SIREN_SIREN_BTN,1.f}});
    check("TONE + SIREN pressed without power: exact zero", btns.peak == 0.0);
    const Result trig = render({{P::SIREN_TRIGGER,1.f}});
    std::printf("  [dbg] trigger rms %.4f peak %.4f crossings %d\n", trig.rms, trig.peak, trig.zeroCrossings);
    check("TRIGGER powers it", trig.rms > 1e-3 && trig.zeroCrossings > 20);
    check("output is finite", trig.finite);
    const Result hold = render({{P::SIREN_HOLD,1.f}});
    check("HOLD powers it like TRIGGER", std::fabs(dB(hold.rms, trig.rms)) < 1.0);

    std::printf("=== volume: linear pot ===\n");
    const Result v25 = render({{P::SIREN_HOLD,1.f},{P::SIREN_VOLUME,0.125f}});
    const Result v50 = render({{P::SIREN_HOLD,1.f},{P::SIREN_VOLUME,0.25f}});
    std::printf("  [dbg] 0.25 vs 0.125: %+.2f dB\n", dB(v50.rms, v25.rms));
    check("doubling the position is +6 dB", std::fabs(dB(v50.rms, v25.rms) - 6.02) < 0.5);
    const Result v0 = render({{P::SIREN_HOLD,1.f},{P::SIREN_VOLUME,0.f}});
    check("position 0: silence (settled)", v0.peak < 1e-5);

    std::printf("=== tone: four positions ===\n");
    int cr[4]; for (int t = 0; t < 4; ++t) {
        // MODE 4, SPEED OFF: the steady note, so the crossings count the pitch alone.
        cr[t] = render({{P::SIREN_HOLD,1.f},{P::SIREN_MODE,1.f},{P::SIREN_SPEED,1.f},{P::SIREN_TONE,t / 3.f}}).zeroCrossings;
        std::printf("  [dbg] tone %d: %d crossings\n", t + 1, cr[t]);
    }
    check("each position rises in pitch", cr[0] < cr[1] && cr[1] < cr[2] && cr[2] < cr[3]);

    std::printf("=== deprecated ids are ignored ===\n");
    const Result depr = render({{P::SIREN_HOLD,1.f},{P::SIREN_CHARGE,1.f},{P::SIREN_DISCHARGE,1.f},{P::SIREN_AMOUNT,1.f},
                                {P::SIREN_DRIVE,1.f},{P::SIREN_OVERSAMPLE,0.f},{P::SIREN_MODEL,1.f},
                                {P::SIREN_COLL_TAU,1.f},{P::SIREN_FALL_TAU,1.f}});
    check("same output level", std::fabs(dB(depr.rms, hold.rms)) < 0.1);
    check("same pitch content", std::abs(depr.zeroCrossings - hold.zeroCrossings) <= hold.zeroCrossings / 50);

    if (failures) { std::printf("=== FAILURES (%d) ===\n", failures); return 1; }
    std::printf("=== ALL PASS ===\n");
    return 0;
}
