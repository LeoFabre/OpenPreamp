// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// native_fx_capture.cpp — capture isolated FX bus outputs from InputCore for
// spectral analysis of the "bit-crush in the highs of reverb/delay" report.
//
// Drives the real production engine (InputCore) via its public API, isolating
// one path at a time by setting the per-input send gains:
//   dry     : defaults (only the dry/moses slot is on)         -> reference
//   delay   : kill dry, open input_a echo send (slot1)         -> dubwize echo
//   reverb  : kill dry, open input_a verb send (slot4)          -> freeverb
//
// A deterministic, NOISE-FREE stimulus (so the measured noise floor is the
// engine's own, not the test signal's): an exponential sweep 50 Hz -> 20 kHz,
// then a 7 kHz tone burst followed by silence (to expose the decay-tail floor).
//
// Output: raw interleaved stereo float32 (L0 R0 L1 R1 ...) — full precision, so
// the analyzer sees the engine's quantization, not the file's.
//
// Build (from repo root):
//   c++ -std=c++17 -O2 -I native-preamp -I native-preamp/dsp/freeverb \
//       -I native-preamp/dsp/sampletower \
//       native-preamp/dsp/freeverb/revmodel.cpp \
//       native-preamp/dsp/freeverb/comb.cpp native-preamp/dsp/freeverb/allpass.cpp \
//       native-preamp/dsp/sampletower/AudioFile.cpp \
//       tools/regression/native_fx_capture.cpp -o /tmp/fx_capture
//   usage: /tmp/fx_capture <dry|delay|reverb> <out.f32> [fs]
#include "InputCore.h"
#include "Params.h"
#include "dump.hpp"
#include <vector>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <algorithm>

// Long steady tone (for stationary-window steady-state spectra: reverb/delay
// reach steady state, so build-up AM sidebands are gone and only genuine
// harmonics / aliasing / quantization grit remain).
static std::vector<float> makeTone(double fs, double hz, double dur) {
    std::vector<float> x((int)(dur * fs), 0.f);
    for (size_t n = 0; n < x.size(); ++n)
        x[n] = 0.2f * (float)std::sin(2.0 * M_PI * hz * (double)n / fs);
    return x;
}

static std::vector<float> makeStimulus(double fs) {
    const double sweepDur = 3.0, toneDur = 0.6, tailDur = 1.0;
    const int nSweep = (int)(sweepDur * fs);
    const int nTone  = (int)(toneDur * fs);
    const int nTail  = (int)(tailDur * fs);
    std::vector<float> x(nSweep + nTone + nTail, 0.f);
    // Exponential sweep 50 Hz -> 20 kHz at -12 dBFS.
    const double f0 = 50.0, f1 = 20000.0, k = std::log(f1 / f0);
    for (int n = 0; n < nSweep; ++n) {
        const double t = (double)n / fs;
        const double phase = 2.0 * M_PI * f0 * sweepDur / k * (std::exp(k * t / sweepDur) - 1.0);
        x[n] = 0.25f * (float)std::sin(phase);
    }
    // 7 kHz tone burst at -18 dBFS, then silence (decay-tail floor probe).
    for (int n = 0; n < nTone; ++n)
        x[nSweep + n] = 0.125f * (float)std::sin(2.0 * M_PI * 7000.0 * (double)n / fs);
    return x;
}

int main(int argc, char** argv) {
    if (argc < 3) {
        std::fprintf(stderr, "usage: %s <dry|delay|reverb> <out.f32> [fs]\n", argv[0]);
        return 2;
    }
    const std::string mode = argv[1];
    const char* outPath = argv[2];
    const float fs = (argc >= 4) ? (float)std::atof(argv[3]) : 48000.f;

    InputCore core;
    core.setSampleRate(fs);
    core.applyDefaults();
    core.loadSamples();

    const float ON = 5.f / 6.f; // norm -> 0 dB
    if (mode == "dry") {
        // defaults already = dry/moses only
    } else if (mode == "delay") {
        core.setParam(ParamId::SENDS_A_G5, 0.f); core.setParam(ParamId::SENDS_B_G5, 0.f);
        core.setParam(ParamId::SENDS_C_G5, 0.f); core.setParam(ParamId::SENDS_D_G5, 0.f);
        core.setParam(ParamId::SENDS_A_G1, ON); // echo
    } else if (mode == "reverb") {
        core.setParam(ParamId::SENDS_A_G5, 0.f); core.setParam(ParamId::SENDS_B_G5, 0.f);
        core.setParam(ParamId::SENDS_C_G5, 0.f); core.setParam(ParamId::SENDS_D_G5, 0.f);
        core.setParam(ParamId::SENDS_A_G4, ON); // verb
    } else {
        std::fprintf(stderr, "unknown mode: %s\n", mode.c_str());
        return 2;
    }

    const unsigned BLOCK = 32;
    auto runSilent = [&](int blocks) {
        float z[BLOCK] = {0}, oL[BLOCK], oR[BLOCK];
        const float* in[4] = { z, z, z, z };
        float* out[2] = { oL, oR };
        for (int b = 0; b < blocks; ++b) core.process(in, out, BLOCK);
    };
    // Settle the send-gain smoothers (~0.5 s of silence) before the stimulus.
    runSilent((int)(0.5 * fs / BLOCK));

    // Optional stimulus override: "toneHZ" (e.g. tone7000) gives a long steady
    // tone for stationary steady-state analysis; default = sweep+burst.
    std::vector<float> stim;
    const char* stimEnv = std::getenv("FX_STIM");
    if (stimEnv && std::strncmp(stimEnv, "tone", 4) == 0)
        stim = makeTone(fs, std::atof(stimEnv + 4), 6.0);
    else
        stim = makeStimulus(fs);
    const int total = (int)stim.size();
    std::vector<float> outL(total, 0.f), outR(total, 0.f);
    float a[BLOCK], zb[BLOCK] = {0};
    for (int off = 0; off < total; off += (int)BLOCK) {
        const int n = std::min((int)BLOCK, total - off);
        for (int i = 0; i < n; ++i) a[i] = stim[off + i];
        const float* in[4] = { a, zb, zb, zb };
        float oL[BLOCK], oR[BLOCK];
        float* out[2] = { oL, oR };
        core.process(in, out, (unsigned)n);
        for (int i = 0; i < n; ++i) { outL[off + i] = oL[i]; outR[off + i] = oR[i]; }
    }
    dump::writeF32(outPath, outL, outR);
    std::fprintf(stderr, "%s: wrote %d frames @ %.0f Hz to %s\n", mode.c_str(), total, fs, outPath);
    return 0;
}
