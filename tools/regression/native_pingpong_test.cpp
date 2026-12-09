// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// native_pingpong_test.cpp — Dubwize ping-pong (double stereo echo) integration.
// Full-graph host test: instancie InputCore, pilote le param DUBWIZE_PING_PONG,
// vérifie (1) plumbing snapshot, (2) présence du double tap à pp=100 %,
// (3) alternance L/R du ping-pong, (4) pas de tap time2 à pp=0.
//
//  c++ -std=c++17 -O2 -I native-preamp -I native-preamp/dsp/freeverb \
//      -I native-preamp/dsp/sampletower \
//      native-preamp/dsp/freeverb/revmodel.cpp native-preamp/dsp/freeverb/comb.cpp \
//      native-preamp/dsp/freeverb/allpass.cpp native-preamp/dsp/sampletower/AudioFile.cpp \
//      tools/regression/native_pingpong_test.cpp -o /tmp/ppt && /tmp/ppt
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

// Read one param's snapshot value by id.
static float snapVal(InputCore& c, P id){
    uint8_t buf[InputCore::kSnapshotBytes];
    c.snapshot(buf);
    uint16_t sid; float sval;
    const unsigned i = (unsigned)id;
    std::memcpy(&sid,  buf + i*6,     sizeof(uint16_t));
    std::memcpy(&sval, buf + i*6 + 2, sizeof(float));
    return sval;
}

int main(){
    int fail = 0;
    const float fs = 48000.f;

    // ── Test 1: plumbing — default 0, settable round-trip via snapshot ──────
    {
        InputCore core; core.setSampleRate(fs); core.applyDefaults();
        float def = snapVal(core, P::DUBWIZE_PING_PONG);
        if (!near(def, 0.f)) { std::printf("native_pingpong_test: FAIL default pp=%.4f expected 0\n", def); ++fail; }
        set(core, P::DUBWIZE_PING_PONG, 0.5f);
        // drain one block so the param queue applies
        float z[32]={0}; const float* in[4]={z,z,z,z}; float oL[32],oR[32]; float* o[2]={oL,oR};
        core.process(in, o, 32);
        float got = snapVal(core, P::DUBWIZE_PING_PONG);
        if (!near(got, 0.5f)) { std::printf("native_pingpong_test: FAIL set pp=%.4f expected 0.5\n", got); ++fail; }
        else std::printf("native_pingpong_test: plumbing OK (default 0, set 0.5 round-trips)\n");
    }

    // ── Test 2: time2 × beatMultiply (iso) ─────────────────────────────────
    // timeLink OFF, time2 = 200 ms brut, beatMult = 0.5 (index 2) → time2 eff = 100 ms.
    // Un burst sur le send echo (canal R du bus echo) doit ré-apparaître à ~100 ms, pas ~200 ms.
    {
        InputCore core; core.setSampleRate(fs); core.applyDefaults();
        set(core, P::SENDS_A_G1, 1.0f);            // echo send 0 dB
        set(core, P::SENDS_A_G5, 0.0f);            // dry off
        set(core, P::DUBWIZE_FEEDBACK, 0.6f);
        set(core, P::DUBWIZE_TONE_TYPE, 0.0f);     // digital
        set(core, P::DUBWIZE_TIME_LINK, 0.0f);     // OFF → canal R utilise time2
        // time2 = 200 ms : toDubwizeTime(n)=1+n*1999 → n=(200-1)/1999
        set(core, P::DUBWIZE_TIME2, (200.f - 1.f) / 1999.f);
        // beatMult = 0.5 → index 2 sur 0..8 → norm = 2/8 = 0.25
        set(core, P::DUBWIZE_BEAT_MULTIPLY, 0.25f);

        const unsigned N = (unsigned)(fs * 0.6f), BLOCK = 32;
        const unsigned T0 = (unsigned)(fs * 0.10f);   // burst à 100 ms (après warmup smoothers)
        std::vector<float> outR(N, 0.f);
        for (unsigned off = 0; off < N; off += BLOCK) {
            unsigned n = std::min(BLOCK, N - off);
            float a[32]={0}, z[32]={0}, oL[32], oR[32];
            // burst impulsionnel de 1 ms sur l'input A à T0
            for (unsigned i=0;i<n;++i){ unsigned g=off+i; a[i] = (g>=T0 && g<T0+(unsigned)(fs*0.001f)) ? 0.5f : 0.f; }
            const float* in[4]={a,z,z,z}; float* o[2]={oL,oR};
            core.process(in, o, n);
            for (unsigned i=0;i<n;++i) outR[off+i]=oR[i];
        }
        auto peakWin=[&](double t0,double t1){ float pk=0; for(unsigned i=(unsigned)(t0*fs);i<(unsigned)(t1*fs)&&i<N;++i) pk=std::max(pk,std::fabs(outR[i])); return pk; };
        // 1er repeat attendu à T0 + time2eff = 100 + 100 = ~200 ms absolu.
        float at100 = peakWin(0.19, 0.21);   // T0+time2eff (100 ms) : le 1er repeat, doit être fort
        // Fenêtre T0+time2raw (200 ms → ~300 ms absolu) : où le BUG (beatMult ignoré) placerait le
        // 1er repeat. Avec le fix, elle ne contient que le 2e écho (train time2eff, atténué par le
        // feedback+filtres) — pas de l'air vide, mais bien < moitié du 1er repeat.
        float at200 = peakWin(0.29, 0.31);
        if (!(at100 > 2.f * at200)) {
            std::printf("native_pingpong_test: FAIL time2xbeat: at~100ms=%.4f at~200ms=%.4f (expect 100>>200)\n", at100, at200);
            ++fail;
        } else std::printf("native_pingpong_test: time2xbeat OK (repeat at time2*beatMult)\n");
    }

    // Helper: rend le master L & R pour un impulse mono sur echo send, à pp donné.
    auto renderPP = [&](float ppNorm, float timeLinkNorm, float time1ms, float time2ms,
                        std::vector<float>& oL, std::vector<float>& oR){
        InputCore core; core.setSampleRate(fs); core.applyDefaults();
        set(core, P::SENDS_A_G1, 1.0f);           // echo send 0 dB
        set(core, P::SENDS_A_G5, 0.0f);           // dry off
        set(core, P::DUBWIZE_FEEDBACK, 0.5f);
        set(core, P::DUBWIZE_TONE_TYPE, 0.0f);    // digital
        set(core, P::DUBWIZE_MOD_DEPTH, 0.0f);    // pas de modulation (loop time-invariant)
        set(core, P::DUBWIZE_TIME_LINK, timeLinkNorm);
        set(core, P::DUBWIZE_TIME,  (time1ms - 1.f) / 1999.f);
        set(core, P::DUBWIZE_TIME2, (time2ms - 1.f) / 1999.f);
        set(core, P::DUBWIZE_BEAT_MULTIPLY, 0.625f);   // ×1 (index 5)
        set(core, P::DUBWIZE_PING_PONG, ppNorm);
        const unsigned N = (unsigned)(fs * 1.2f), BLOCK = 32;
        const unsigned T0 = (unsigned)(fs * 0.20f);    // burst à 200 ms
        oL.assign(N, 0.f); oR.assign(N, 0.f);
        for (unsigned off = 0; off < N; off += BLOCK) {
            unsigned n = std::min(BLOCK, N - off);
            float a[32]={0}, z[32]={0}, xL[32], xR[32];
            for (unsigned i=0;i<n;++i){ unsigned g=off+i; a[i] = (g>=T0 && g<T0+(unsigned)(fs*0.001f)) ? 0.6f : 0.f; }
            const float* in[4]={a,z,z,z}; float* o[2]={xL,xR};
            core.process(in, o, n);
            for (unsigned i=0;i<n;++i){ oL[off+i]=xL[i]; oR[off+i]=xR[i]; }
        }
    };
    auto peakLR=[&](const std::vector<float>& v,double t0,double t1){ float pk=0; for(unsigned i=(unsigned)(t0*fs);i<(unsigned)(t1*fs)&&i<v.size();++i) pk=std::max(pk,std::fabs(v[i])); return pk; };

    // ── Test 3: double tap à pp=100 % (time1=200 ms, time2=350 ms) ──────────
    // Burst à 200 ms → repeats attendus à 200+200=400 ms (tap1) ET 200+350=550 ms (tap2).
    //
    // Discriminant : on regarde UN SEUL canal (L). Avec timeLink=OFF, un moteur
    // unique non-orchestré route time1 → L ET time2 → R (jamais les deux temps sur
    // le même canal — voir Test 5, pp=0, où L n'a QUE le tap time1). Seule la somme
    // ppA (time1) + ppB (time2) peut poser un tap time1 ET un tap time2 sur L.
    // `max(peakL, peakR)` ne discriminait donc rien : un moteur seul passait déjà.
    // Mesuré empiriquement (branche courante, orchestration active) : L@400ms=0.2406,
    // L@550ms=0.2406, L@470ms(gap)=0.00001, R=0 aux trois fenêtres → tout l'écho
    // ping-pong à pp=100% atterrit sur L à ce burst (bounce net, cf Test 4).
    {
        std::vector<float> L, R;
        renderPP(1.0f, 0.0f, 200.f, 350.f, L, R);   // pp=100 %, timeLink OFF
        float l_tap1 = peakLR(L, 0.39, 0.41);   // 400 ms (time1) — canal L uniquement
        float l_tap2 = peakLR(L, 0.54, 0.56);   // 550 ms (time2) — canal L uniquement
        float l_gap  = peakLR(L, 0.46, 0.48);   // ~470 ms : plancher entre les deux taps
        if (!(l_tap1 > 3.f*l_gap && l_tap2 > 3.f*l_gap)) {
            std::printf("native_pingpong_test: FAIL double-tap: l_tap1=%.4f l_tap2=%.4f l_gap=%.4f\n", l_tap1, l_tap2, l_gap);
            ++fail;
        } else std::printf("native_pingpong_test: double-tap OK (L carries BOTH time1 AND time2 taps)\n");
    }

    // ── Test 4: alternance L/R du ping-pong à pp=100 % ──────────────────────
    // Avec cf=100 %, tap1 (400 ms) et le repeat suivant du même engine (600 ms) sont sur des canaux opposés.
    {
        std::vector<float> L, R;
        renderPP(1.0f, 1.0f, 200.f, 200.f, L, R);   // timeLink ON → un seul train, bounce net
        float l1 = peakLR(L,0.39,0.41), r1 = peakLR(R,0.39,0.41);   // repeat 1 @400 ms
        float l2 = peakLR(L,0.59,0.61), r2 = peakLR(R,0.59,0.61);   // repeat 2 @600 ms
        bool bounce = ((l1 > r1) && (r2 > l2)) || ((r1 > l1) && (l2 > r2));
        if (!bounce) {
            std::printf("native_pingpong_test: FAIL bounce: r1(L=%.4f R=%.4f) r2(L=%.4f R=%.4f)\n", l1,r1,l2,r2);
            ++fail;
        } else std::printf("native_pingpong_test: bounce OK (L/R alternation)\n");
    }

    // ── Test 5: pp=0 → PAS de tap time2 (le blend est bien gaté) ────────────
    // time1=200 ms, time2=350 ms, timeLink OFF, pp=0. Le canal L (=time1) ne doit
    // rien poser au tap time2 (550 ms) au-delà du plancher.
    {
        std::vector<float> L, R;
        renderPP(0.0f, 0.0f, 200.f, 350.f, L, R);
        float lTap1 = peakLR(L,0.39,0.41);   // 400 ms : présent (time1 sur L)
        float lTap2 = peakLR(L,0.54,0.56);   // 550 ms : ne doit PAS venir d'un tap ppB
        if (!(lTap1 > 5.f*lTap2)) {
            std::printf("native_pingpong_test: FAIL pp0-gate: L@400=%.4f L@550=%.4f (expect 400>>550)\n", lTap1, lTap2);
            ++fail;
        } else std::printf("native_pingpong_test: pp0-gate OK (no time2 tap at pp=0)\n");
    }

    if (fail) { std::printf("native_pingpong_test: %d FAILURE(S)\n", fail); return 1; }
    std::printf("native_pingpong_test: ALL OK\n");
    return 0;
}
