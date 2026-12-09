// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// native_echo_vs_dry_test.cpp — full-graph A/B: is the echo louder than the dry
// at matched 0 dB sends? Two isolated passes on the SAME snare-like burst:
//   DRY-only : echo send=0, dry(slot5)=1.0  → master peak/RMS = dry reference
//   ECHO-only: dry=0, echo send=1.0, fb 100% → master peak/RMS = echo repeats
// If ECHO > DRY, the graph has a gain asymmetry. Both at "0 dB" (norm 1.0).
//
//  c++ -std=c++17 -O2 -I native-preamp -I native-preamp/dsp/freeverb \
//      -I native-preamp/dsp/sampletower \
//      native-preamp/dsp/freeverb/revmodel.cpp native-preamp/dsp/freeverb/comb.cpp \
//      native-preamp/dsp/freeverb/allpass.cpp native-preamp/dsp/sampletower/AudioFile.cpp \
//      tools/regression/native_echo_vs_dry_test.cpp -o /tmp/edt && /tmp/edt
#include "InputCore.h"
#include "Params.h"
#include <cstdio>
#include <cmath>
#include <vector>
#include <algorithm>

using P = ParamId;
static void set(InputCore& c, P id, float v){ ParamMsg m; m.id=(uint16_t)id; m.v=v; c.pushParam(m); }

// Run the engine for N samples; input A driven by `src`, others silent. Returns master L.
static std::vector<float> run(bool echoOn, bool dryOn, const std::vector<float>& src) {
    const float fs = 48000.f; const unsigned BLOCK = 32;
    InputCore core; core.setSampleRate(fs); core.applyDefaults(); core.loadSamples();
    set(core, P::SENDS_A_G1, echoOn ? 1.0f : 0.0f);   // echo send 0 dB / off
    set(core, P::SENDS_A_G5, dryOn  ? 1.0f : 0.0f);    // dry/moses 0 dB / off
    set(core, P::DUBWIZE_FEEDBACK, 1.0f);              // 100%
    set(core, P::DUBWIZE_TONE_TYPE, 0.0f);             // digital
    // drain a few blocks of silence so param queue applies + smoothers settle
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

static float peakIn(const std::vector<float>& v, double t0, double t1, float fs){
    float pk=0; for(unsigned i=(unsigned)(t0*fs); i<(unsigned)(t1*fs) && i<v.size(); ++i) pk=std::max(pk,std::fabs(v[i])); return pk;
}
static float rmsIn(const std::vector<float>& v, double t0, double t1, float fs){
    double a=0; unsigned n=0; for(unsigned i=(unsigned)(t0*fs); i<(unsigned)(t1*fs)&&i<v.size(); ++i){a+=(double)v[i]*v[i];++n;} return n?std::sqrt(a/n):0;
}

int main(){
    const float fs=48000.f;
    const unsigned N=(unsigned)(fs*2.5);
    // snare-ish: 30 ms noise burst at t=600 ms (after a 0.6 s warmup so the
    // delay-time + feedback smoothers have fully settled; otherwise the burst is
    // read back through a still-ramping delay and smeared away — a test artifact).
    const float T0=0.6f;
    std::vector<float> snare(N,0.f);
    unsigned seed=7; auto rnd=[&](){seed=seed*1664525u+1013904223u; return ((int)(seed>>9)/4194304.0f)-1.0f;};
    for(unsigned i=0;i<(unsigned)(0.03f*fs);++i){ float e=std::exp(-(float)i/(0.006f*fs)); snare[(unsigned)(T0*fs)+i]=0.5f*rnd()*e; }

    auto dry  = run(false,true, snare);
    auto echo = run(true, false, snare);

    const float dryPk  = peakIn(dry, T0-0.01,T0+0.07, fs);    // dry snare region
    const float ePk1   = peakIn(echo,T0+0.19,T0+0.27, fs);    // first repeat (200ms delay)
    const float ePk2   = peakIn(echo,T0+0.39,T0+0.47, fs);    // second repeat
    printf("SNARE  dry peak=%.4f  | echo repeat1 peak=%.4f (%+.2f dB)  repeat2=%.4f (%+.2f dB)\n",
           dryPk, ePk1, 20*std::log10(ePk1/dryPk), ePk2, 20*std::log10(ePk2/dryPk));

    // continuous white noise
    std::vector<float> noise(N,0.f);
    for(unsigned i=0;i<N;++i) noise[i]=0.2f*rnd();
    auto dryN  = run(false,true, noise);
    auto echoN = run(true, false, noise);
    const float dryR  = rmsIn(dryN, 2.0,2.5, fs);
    const float echoR = rmsIn(echoN,2.0,2.5, fs);
    printf("NOISE  dry RMS=%.5f | echo-only steady RMS=%.5f (%+.2f dB)\n",
           dryR, echoR, 20*std::log10(echoR/dryR));
    return 0;
}
