// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// native_decim_enable_test.cpp — Dubwize Decimation on/off (DUBWIZE_DECIM_ENABLED, 2026-09-24).
// Full-graph host test: instancie InputCore, envoie un sinus dans l'echo, et vérifie :
//   (1) plumbing — défaut 0, set 1 round-trip via snapshot ;
//   (2) OFF : Erosion (Bit Crush) est INERTE — rendu bit-exact avec ou sans crush.
//       C'est le comportement d'avant l'id : rien ne mettait decimEnabled à true ;
//   (3) ON + Erosion 0 : bit-exact avec OFF (ratio du décimateur fixé à 1.0 → il
//       retient chaque échantillon) — allumer le switch ne change pas le son ;
//   (4) ON + Erosion : le crush agit (écart mesurable vs OFF).
//
//  c++ -std=c++17 -O2 -I native-preamp -I native-preamp/dsp/freeverb \
//      -I native-preamp/dsp/sampletower \
//      native-preamp/dsp/freeverb/revmodel.cpp native-preamp/dsp/freeverb/comb.cpp \
//      native-preamp/dsp/freeverb/allpass.cpp native-preamp/dsp/sampletower/AudioFile.cpp \
//      tools/regression/native_decim_enable_test.cpp -o /tmp/dect && /tmp/dect
#include "InputCore.h"
#include "Params.h"
#include <cstdio>
#include <cstring>
#include <cmath>
#include <vector>
#include <algorithm>

using P = ParamId;
static void set(InputCore& c, P id, float v){ ParamMsg m; m.id=(uint16_t)id; m.v=v; c.pushParam(m); }
static bool near(float a, float b, float eps=1e-4f){ return std::fabs(a-b) <= eps; }

static float snapVal(InputCore& c, P id){
    uint8_t buf[InputCore::kSnapshotBytes];
    c.snapshot(buf);
    float sval;
    std::memcpy(&sval, buf + (unsigned)id*6 + 2, sizeof(float));
    return sval;
}

int main(){
    int fail = 0;
    const float fs = 48000.f;

    {
        InputCore core; core.setSampleRate(fs); core.applyDefaults();
        float def = snapVal(core, P::DUBWIZE_DECIM_ENABLED);
        if (!near(def, 0.f)) { std::printf("native_decim_enable_test: FAIL default=%.4f expected 0\n", def); ++fail; }
        set(core, P::DUBWIZE_DECIM_ENABLED, 1.0f);
        float z[32]={0}; const float* in[4]={z,z,z,z}; float oL[32],oR[32]; float* o[2]={oL,oR};
        core.process(in, o, 32);
        float got = snapVal(core, P::DUBWIZE_DECIM_ENABLED);
        if (!near(got, 1.f)) { std::printf("native_decim_enable_test: FAIL set=%.4f expected 1\n", got); ++fail; }
        else std::printf("native_decim_enable_test: plumbing OK (default 0, set 1 round-trips)\n");
    }

    // Echo seul sur le master (dry off), un sinus 440 Hz à -6 dBFS sur l'input A.
    auto render = [&](float decimNorm, float crushNorm, std::vector<float>& out){
        InputCore core; core.setSampleRate(fs); core.applyDefaults();
        set(core, P::SENDS_A_G1, 1.0f);           // echo send 0 dB
        set(core, P::SENDS_A_G5, 0.0f);           // dry off
        set(core, P::DUBWIZE_FEEDBACK, 0.5f);
        set(core, P::DUBWIZE_TONE_TYPE, 0.0f);    // digital
        set(core, P::DUBWIZE_MOD_DEPTH, 0.0f);
        set(core, P::DUBWIZE_DECIM_ENABLED, decimNorm);
        set(core, P::DUBWIZE_BIT_CRUSH, crushNorm);
        const unsigned N = (unsigned)(fs * 1.0f), BLOCK = 32;
        out.assign(2 * N, 0.f);
        for (unsigned off = 0; off < N; off += BLOCK) {
            unsigned n = std::min(BLOCK, N - off);
            float a[32]={0}, z[32]={0}, xL[32], xR[32];
            for (unsigned i=0;i<n;++i) a[i] = 0.5f * std::sin(2.0 * M_PI * 440.0 * (off+i) / fs);
            const float* in[4]={a,z,z,z}; float* o[2]={xL,xR};
            core.process(in, o, n);
            for (unsigned i=0;i<n;++i){ out[2*(off+i)] = xL[i]; out[2*(off+i)+1] = xR[i]; }
        }
    };
    auto maxDiff = [](const std::vector<float>& a, const std::vector<float>& b){
        float d = 0; for (size_t i=0;i<a.size();++i) d = std::max(d, std::fabs(a[i]-b[i])); return d;
    };
    auto peak = [](const std::vector<float>& a){ float p=0; for (float v : a) p = std::max(p, std::fabs(v)); return p; };

    // Bit Crush norm 0.05 → depth 0.1 : quantification grossière, audible.
    const float CRUSH = 0.05f;
    std::vector<float> offClean, offCrush, onClean, onCrush;
    render(0.f, 0.f,   offClean);
    render(0.f, CRUSH, offCrush);
    render(1.f, 0.f,   onClean);
    render(1.f, CRUSH, onCrush);

    if (peak(offClean) < 0.01f) {
        std::printf("native_decim_enable_test: FAIL echo path silent (peak=%.5f) — test proves nothing\n", peak(offClean));
        ++fail;
    }

    float dOff = maxDiff(offClean, offCrush);
    if (dOff != 0.f) { std::printf("native_decim_enable_test: FAIL OFF: crush changed output (maxDiff=%g)\n", dOff); ++fail; }
    else std::printf("native_decim_enable_test: OFF OK (Erosion inert, bit-exact)\n");

    float dOnClean = maxDiff(offClean, onClean);
    if (dOnClean != 0.f) { std::printf("native_decim_enable_test: FAIL ON+crush0 not bit-exact vs OFF (maxDiff=%g)\n", dOnClean); ++fail; }
    else std::printf("native_decim_enable_test: ON + Erosion 0 OK (bit-exact vs OFF)\n");

    float dOnCrush = maxDiff(offClean, onCrush);
    if (!(dOnCrush > 0.01f)) { std::printf("native_decim_enable_test: FAIL ON+crush: no effect (maxDiff=%g)\n", dOnCrush); ++fail; }
    else std::printf("native_decim_enable_test: ON + Erosion OK (crush acts, maxDiff=%.4f)\n", dOnCrush);

    std::printf(fail ? "native_decim_enable_test: %d FAILURE(S)\n" : "native_decim_enable_test: ALL PASS\n", fail);
    return fail ? 1 : 0;
}
