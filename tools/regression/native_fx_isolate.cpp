// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// native_fx_isolate.cpp — feed a clean externally-generated tone through each
// reverb/delay COMPONENT in isolation, to localize the HF harmonic/IMD source.
// Writes <prefix>_<stage>.f32 for: revmodel, verbin, verbchain, dubwize.
//
// Build (from repo root):
//   c++ -std=c++17 -O2 -I native-preamp/dsp -I native-preamp/dsp/freeverb \
//       -I native-preamp/dsp/dubwize \
//       native-preamp/dsp/freeverb/revmodel.cpp native-preamp/dsp/freeverb/comb.cpp \
//       native-preamp/dsp/freeverb/allpass.cpp \
//       tools/regression/native_fx_isolate.cpp -o /tmp/fx_isolate
#include "Strip.hpp"
#include "revmodel.hpp"
#include "DubwizeEngine.hpp"
#include "dump.hpp"
#include <vector>
#include <cmath>
#include <cstdio>

static constexpr double FS = 48000.0;
static constexpr double HZ = 7000.0;
static constexpr int    N  = (int)(6.0 * FS);
static constexpr int    BL = 32;

static std::vector<float> tone() {
    std::vector<float> x(N);
    for (int n = 0; n < N; ++n) x[n] = 0.2f * (float)std::sin(2.0*M_PI*HZ*n/FS);
    return x;
}
static void writeMono(const char* p, const std::vector<float>& m) {
    dump::writeF32(p, m, m);
}

int main(int argc, char** argv) {
    const char* pre = argc >= 2 ? argv[1] : "/tmp/iso";
    const std::vector<float> x = tone();
    char path[256];

    // 1) revmodel alone (room 0.7, damp 0.5, wet 1, dry 0, width 1) ----------
    {
        revmodel rv;
        rv.setroomsize(0.7f); rv.setdamp(0.5f); rv.setwet(1.f); rv.setdry(0.f); rv.setwidth(1.f);
        std::vector<float> oL(N), oR(N);
        std::vector<float> in = x; // processreplace reads L and R
        for (int off = 0; off < N; off += BL) {
            int n = std::min(BL, N-off);
            rv.processreplace(&in[off], &in[off], &oL[off], &oR[off], n, 1);
        }
        std::snprintf(path,sizeof path,"%s_revmodel.f32",pre); dump::writeF32(path, oL, oR);
    }

    // 2) verbInStrip alone (HP 80 Q0.7, LP 8004 Q0.7, gain 0 dB) --------------
    {
        nxstrip::Strip s; s.setSampleRate(FS);
        s.setHpOn(true); s.setHpFreq(80.f); s.setHpQ(0.7f);
        s.setLpOn(true); s.setLpFreq(8004.f); s.setLpQ(0.7f);
        s.setGainLin(1.f);
        std::vector<float> o(N);
        for (int off = 0; off < N; off += BL) { int n=std::min(BL,N-off); s.process(&x[off], &o[off], n); }
        std::snprintf(path,sizeof path,"%s_verbin.f32",pre); writeMono(path, o);
    }

    // 3) full reverb chain: verbInStrip -> revmodel -> verbOutStrip ----------
    {
        nxstrip::Strip in; in.setSampleRate(FS);
        in.setHpOn(true); in.setHpFreq(80.f); in.setHpQ(0.7f);
        in.setLpOn(true); in.setLpFreq(8004.f); in.setLpQ(0.7f); in.setGainLin(1.f);
        revmodel rv; rv.setroomsize(0.7f); rv.setdamp(0.5f); rv.setwet(1.f); rv.setdry(0.f); rv.setwidth(1.f);
        nxstrip::Strip outS; outS.setSampleRate(FS);
        outS.setHpOn(true); outS.setHpFreq(80.f); outS.setHpQ(0.7f); outS.setLpOn(false); outS.setGainLin(1.f);
        std::vector<float> a(N), vL(N), vR(N), oL(N), oR(N);
        for (int off=0; off<N; off+=BL){ int n=std::min(BL,N-off); in.process(&x[off], &a[off], n); }
        for (int off=0; off<N; off+=BL){ int n=std::min(BL,N-off); rv.processreplace(&a[off],&a[off],&vL[off],&vR[off],n,1); }
        for (int off=0; off<N; off+=BL){ int n=std::min(BL,N-off); outS.process(&vL[off], &oL[off], n); outS.process(&vR[off], &oR[off], n); }
        std::snprintf(path,sizeof path,"%s_verbchain.f32",pre); dump::writeF32(path, oL, oR);
        std::snprintf(path,sizeof path,"%s_chain_pre.f32",pre); writeMono(path, a);    // post verbInStrip
        std::snprintf(path,sizeof path,"%s_chain_mid.f32",pre); dump::writeF32(path, vL, vR); // post revmodel
    }

    // 3b) FIXED reverb chain: verbOutStrip with SEPARATE per-channel state -----
    {
        nxstrip::Strip in; in.setSampleRate(FS);
        in.setHpOn(true); in.setHpFreq(80.f); in.setHpQ(0.7f);
        in.setLpOn(true); in.setLpFreq(8004.f); in.setLpQ(0.7f); in.setGainLin(1.f);
        revmodel rv; rv.setroomsize(0.7f); rv.setdamp(0.5f); rv.setwet(1.f); rv.setdry(0.f); rv.setwidth(1.f);
        nxstrip::Strip outL_, outR_;             // <-- one instance PER channel
        for (auto* s : {&outL_, &outR_}) {
            s->setSampleRate(FS); s->setHpOn(true); s->setHpFreq(80.f); s->setHpQ(0.7f);
            s->setLpOn(false); s->setGainLin(1.f);
        }
        std::vector<float> a(N), vL(N), vR(N), oL(N), oR(N);
        for (int off=0; off<N; off+=BL){ int n=std::min(BL,N-off); in.process(&x[off], &a[off], n); }
        for (int off=0; off<N; off+=BL){ int n=std::min(BL,N-off); rv.processreplace(&a[off],&a[off],&vL[off],&vR[off],n,1); }
        for (int off=0; off<N; off+=BL){ int n=std::min(BL,N-off); outL_.process(&vL[off], &oL[off], n); outR_.process(&vR[off], &oR[off], n); }
        std::snprintf(path,sizeof path,"%s_verbchain_fixed.f32",pre); dump::writeF32(path, oL, oR);
    }

    // 3c) processPair() candidate (single instance, float NEON lane state) ----
    {
        nxstrip::Strip in; in.setSampleRate(FS);
        in.setHpOn(true); in.setHpFreq(80.f); in.setHpQ(0.7f);
        in.setLpOn(true); in.setLpFreq(8004.f); in.setLpQ(0.7f); in.setGainLin(1.f);
        revmodel rv; rv.setroomsize(0.7f); rv.setdamp(0.5f); rv.setwet(1.f); rv.setdry(0.f); rv.setwidth(1.f);
        nxstrip::Strip outS; outS.setSampleRate(FS);
        outS.setHpOn(true); outS.setHpFreq(80.f); outS.setHpQ(0.7f); outS.setLpOn(false); outS.setGainLin(1.f);
        std::vector<float> a(N), vL(N), vR(N), oL(N), oR(N);
        for (int off=0; off<N; off+=BL){ int n=std::min(BL,N-off); in.process(&x[off], &a[off], n); }
        for (int off=0; off<N; off+=BL){ int n=std::min(BL,N-off); rv.processreplace(&a[off],&a[off],&vL[off],&vR[off],n,1); }
        for (int off=0; off<N; off+=BL){ int n=std::min(BL,N-off); outS.processPair(&vL[off],&vR[off],&oL[off],&oR[off],n); }
        std::snprintf(path,sizeof path,"%s_verbchain_pair.f32",pre); dump::writeF32(path, oL, oR);
    }

    // 4) dubwize alone (default DelayParams/EffectsParams) -------------------
    {
        dubwize::DubwizeEngine e; e.prepare(FS, BL);
        std::vector<float> oL(N), oR(N);
        for (int i=0;i<N;++i){ oL[i]=x[i]; oR[i]=x[i]; }
        for (int off=0; off<N; off+=BL){ int n=std::min(BL,N-off); float* b[2]={&oL[off],&oR[off]}; e.process(b,2,n); }
        std::snprintf(path,sizeof path,"%s_dubwize.f32",pre); dump::writeF32(path, oL, oR);
    }
    std::fprintf(stderr, "wrote %s_{revmodel,verbin,verbchain,dubwize}.f32\n", pre);
    return 0;
}
