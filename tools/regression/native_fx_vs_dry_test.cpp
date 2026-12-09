// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// native_fx_vs_dry_test.cpp — full-graph A/B sweep: how much louder/quieter is
// each FX return than the dry/moses path, across a grid of feedback/wet
// settings? Each pass drives input A through InputCore with one send at 0 dB
// and the rest off; the dB vs dry tells where each FX exceeds the dry path and
// what compensating return trim aligns it.
//
// Two signals:
//   • continuous white noise + a tiny floor → steady-state RMS (no denormal NaN)
//   • a 30 ms burst riding on the floor → transient peak (echo/grain real case)
//
//  c++ -std=c++17 -O2 -I native-preamp -I native-preamp/dsp/freeverb \
//      -I native-preamp/dsp/sampletower \
//      native-preamp/dsp/freeverb/revmodel.cpp native-preamp/dsp/freeverb/comb.cpp \
//      native-preamp/dsp/freeverb/allpass.cpp native-preamp/dsp/sampletower/AudioFile.cpp \
//      tools/regression/native_fx_vs_dry_test.cpp -o /tmp/fvd && /tmp/fvd
#include "InputCore.h"
#include "Params.h"
#include <cstdio>
#include <cmath>
#include <vector>
#include <algorithm>
#include <string>
#include <utility>

using P = ParamId;
struct Ov { P id; float v; };
static void set(InputCore& c, P id, float v){ ParamMsg m; m.id=(uint16_t)id; m.v=v; c.pushParam(m); }

// slot: which send to raise to 0 dB (G1 echo, G2 grain, G4 verb, G5 dry).
static std::vector<float> run(P slot, const std::vector<Ov>& ovs, const std::vector<float>& src) {
    const unsigned BLOCK = 32;
    InputCore core; core.setSampleRate(48000.f); core.applyDefaults(); core.loadSamples();
    for (P s : {P::SENDS_A_G1,P::SENDS_A_G2,P::SENDS_A_G4,P::SENDS_A_G5}) set(core, s, 0.f);
    set(core, slot, 1.0f);
    for (auto& o : ovs) set(core, o.id, o.v);
    std::vector<float> out(src.size(), 0.f);
    for (unsigned off = 0; off < src.size(); off += BLOCK) {
        unsigned n = std::min(BLOCK, (unsigned)src.size() - off);
        float a[BLOCK], z[BLOCK]={0}, oL[BLOCK], oR[BLOCK];
        for (unsigned i=0;i<n;++i) a[i]=src[off+i];
        const float* in[4]={a,z,z,z}; float* o[2]={oL,oR};
        core.process(in,o,n);
        for (unsigned i=0;i<n;++i) out[off+i]=oL[i];
    }
    return out;
}
static double rmsIn(const std::vector<float>& v, double t0, double t1, float fs){
    double a=0; unsigned n=0;
    for(unsigned i=(unsigned)(t0*fs); i<(unsigned)(t1*fs)&&i<v.size(); ++i){a+=(double)v[i]*v[i];++n;}
    return n?std::sqrt(a/n):0;
}
static float peakIn(const std::vector<float>& v, double t0, double t1, float fs){
    float pk=0; for(unsigned i=(unsigned)(t0*fs); i<(unsigned)(t1*fs)&&i<v.size(); ++i) pk=std::max(pk,std::fabs(v[i])); return pk;
}
static double dB(double x, double ref){ return 20.0*std::log10((x>1e-12?x:1e-12)/(ref>1e-12?ref:1e-12)); }

int main(){
    const float fs=48000.f;
    const unsigned N=(unsigned)(fs*5.0);
    unsigned seed=7; auto rnd=[&](){seed=seed*1664525u+1013904223u; return ((int)(seed>>9)/4194304.0f)-1.0f;};

    std::vector<float> noise(N,0.f);
    for(unsigned i=0;i<N;++i) noise[i]=0.2f*rnd();

    const std::vector<Ov> none;
    const double dryR = rmsIn(run(P::SENDS_A_G5, none, noise), 3.5,4.5, fs);
    printf("=== STEADY-STATE RMS vs dry (continuous white noise) — dry ref RMS=%.6f ===\n", dryR);

    auto line=[&](const char* tag, P slot, const std::vector<Ov>& ovs){
        double r = rmsIn(run(slot, ovs, noise), 3.5,4.5, fs);
        printf("  %-30s RMS=%.6f  (%+.2f dB vs dry)\n", tag, r, dB(r,dryR));
    };
    printf("-- ECHO (send 0dB), sweep feedback --\n");
    line("echo fb=0%",   P::SENDS_A_G1, {{P::DUBWIZE_FEEDBACK,0.0f}});
    line("echo fb=50%",  P::SENDS_A_G1, {{P::DUBWIZE_FEEDBACK,0.5f}});
    line("echo fb=100%", P::SENDS_A_G1, {{P::DUBWIZE_FEEDBACK,1.0f}});
    line("echo default (no ov)",    P::SENDS_A_G1, none);
    printf("-- GRAIN (send 0dB), sweep drywet --\n");
    line("grain wet=25%",  P::SENDS_A_G2, {{P::GRAINDR_DRYWET,0.25f}});
    line("grain wet=50%",  P::SENDS_A_G2, {{P::GRAINDR_DRYWET,0.5f}});
    line("grain wet=100%", P::SENDS_A_G2, {{P::GRAINDR_DRYWET,1.0f}});
    line("grain default (no ov)", P::SENDS_A_G2, none);
    printf("-- VERB (send 0dB), sweep wet --\n");
    line("verb wet=33% (freeverb unity)", P::SENDS_A_G4, {{P::REVERB_WET,0.3333f}});
    line("verb wet=50%",  P::SENDS_A_G4, {{P::REVERB_WET,0.5f}});
    line("verb wet=100%", P::SENDS_A_G4, {{P::REVERB_WET,1.0f}});
    line("verb default (no ov)", P::SENDS_A_G4, none);

    // ── Transient: burst at t=1.0 s riding on a low floor (no NaN). ──────────
    const float T0=1.0f, floor=0.0008f; // floor ~ -62 dB
    std::vector<float> burst(N,0.f);
    for(unsigned i=0;i<N;++i) burst[i]=floor*rnd();
    for(unsigned i=0;i<(unsigned)(0.03f*fs);++i){ float e=std::exp(-(float)i/(0.006f*fs)); burst[(unsigned)(T0*fs)+i]+=0.5f*rnd()*e; }

    auto dryBurst = run(P::SENDS_A_G5, none, burst);
    const float dryPk = peakIn(dryBurst, T0-0.005, T0+0.06, fs);
    long bad=-1; for(unsigned i=0;i<dryBurst.size();++i) if(!std::isfinite(dryBurst[i])){bad=(long)i;break;}
    printf("=== TRANSIENT peak vs dry (30ms burst on -62dB floor) — dry peak=%.4f  [NaN idx=%ld] ===\n", dryPk, bad);
    auto pk=[&](const char* tag, P slot, const std::vector<Ov>& ovs, double r0, double r1){
        auto o = run(slot, ovs, burst);
        float p = peakIn(o, r0, r1, fs);
        printf("  %-30s peak=%.4f  (%+.2f dB vs dry)\n", tag, p, dB(p,dryPk));
    };
    pk("echo fb=50% repeat1",  P::SENDS_A_G1, {{P::DUBWIZE_FEEDBACK,0.5f}}, T0+0.18, T0+0.30);
    pk("echo fb=100% repeat1", P::SENDS_A_G1, {{P::DUBWIZE_FEEDBACK,1.0f}}, T0+0.18, T0+0.30);
    pk("grain default tail",   P::SENDS_A_G2, none, T0, T0+0.5);
    pk("verb default tail",    P::SENDS_A_G4, none, T0, T0+0.5);
    pk("verb wet=33% tail",    P::SENDS_A_G4, {{P::REVERB_WET,0.3333f}}, T0, T0+0.5);
    return 0;
}
