// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// native_desktop_render_test.cpp — Epic 7 desktop JUCE port (audio verification harness).
//
// AUTOMATES THE MANUAL "FX loop audible via internal loopback" LISTEN (7.1 AC10, 7.3 audio proof).
// That gate is a PRESENCE/ROUTING check — binary and measurable — so it does not need an ear. This
// drives the REAL desktop audio path (real InputCore + real Patchbay + real internal loopback) through
// the shared seam nxhost::processDeviceBuffer(), with NO JUCE and NO audio device, under qemu-aarch64
// in build-tests.sh run-all. It replaces the ear for two classes of check and NO more:
//
//   PRESENCE (type 1): is the loop closed? is it audible? right channels? — PASS/FAIL, vectors 1/3/4.
//   REGRESSION (type 2): did the render drift unintentionally? — a compact signature vs a committed
//                        golden with tolerance (vector 2), NEXUS_BLESS=1 to re-bless on purpose.
//
// It does NOT judge VOICING ("does it sound good") — that stays an ear A/B in tools/audition/ by
// design (see the dsp-curves-settled-by-ear rule). This proves the loop CARRIES signal and the render
// has not MOVED; it says nothing about taste.
//
// The single-variable control (memory ab-tests-need-a-single-variable-control): every presence claim
// runs the SAME input twice, changing exactly one thing — the FX loop closed vs open — so a non-silent
// master is attributable to the loop and nothing else.
//
// Compile & run (from repo root):
//   c++ -std=c++17 -O2 -I native-preamp -I native-preamp/dsp/freeverb -I native-preamp/dsp/sampletower \
//       native-preamp/dsp/freeverb/revmodel.cpp native-preamp/dsp/freeverb/comb.cpp \
//       native-preamp/dsp/freeverb/allpass.cpp native-preamp/dsp/sampletower/AudioFile.cpp \
//       tools/regression/native_desktop_render_test.cpp -o /tmp/deskrender && /tmp/deskrender
//   NEXUS_BLESS=1 /tmp/deskrender    # re-generate the regression golden (do this on aarch64 — the gate)

#include "host/DesktopHostProcess.h"   // the seam under test (pulls Patchbay, ChannelMap, InputCore, seam)
#include "host/ChannelMap.h"
#include "Params.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <string>
#include <vector>
#include <algorithm>

using P = ParamId;

namespace {

constexpr float    kFs           = 48000.f;
constexpr unsigned kMeasureSmp   = 2048;    // steady-state window captured at the end of each render
constexpr unsigned kWarmSmp      = 384000;  // 8 s @ 48k — settle the slow send-gain smoother + biquads

unsigned g_failures = 0;
void check(const char* tag, bool ok) {
    std::printf("  [%s] %s\n", ok ? "PASS" : "FAIL", tag);
    if (!ok) ++g_failures;
}

void setP(InputCore& c, P id, float v) { ParamMsg m; m.id = (uint16_t)id; m.v = v; c.pushParam(m); }

float rms(const float* x, unsigned n) {
    double s = 0.0; for (unsigned i = 0; i < n; ++i) s += (double)x[i] * x[i];
    return (float)std::sqrt(s / (n ? n : 1));
}

// A deterministic, chunk-INDEPENDENT broadband input: the sample at absolute position i is a pure
// function of i, so a 128-frame render and a 480-frame render see the SAME stream at the same
// positions (that is what makes the buffer-size-transparency check, vector 4, meaningful). Constant
// envelope so the settled steady state is well-defined and block-size-independent. L and R are
// DECORRELATED (different hash salt) on purpose: with identical L/R the master would be symmetric and
// an L/R transposition anywhere in the routing (master or FX return) would be invisible; decorrelated,
// masterRmsL != masterRmsR and a swap flips the per-channel golden -> caught.
float inSampleL(unsigned i) {
    uint32_t h = i * 2654435761u + 1013904223u;
    h ^= h >> 15; h *= 2246822519u; h ^= h >> 13;
    return 0.4f * ((float)(h >> 8) / 8388608.0f - 1.0f);   // ~[-0.4, 0.4]
}
float inSampleR(unsigned i) {
    uint32_t h = i * 40503u + 0x9E3779B9u;                 // different salt -> decorrelated from L
    h ^= h >> 16; h *= 2654435761u; h ^= h >> 13;
    return 0.2f * ((float)(h >> 8) / 8388608.0f - 1.0f);   // HALF L's amplitude: makes masterRmsL !=
                                                           // masterRmsR, so an L/R swap flips the golden
}

// Fixed one-pole high-pass; hfRatio = rms(hp(x)) / rms(x) is a cheap, FP-stable tonal-drift metric
// (no DFT). A filter-coeff drift that barely moves RMS still moves this ratio.
float hfRatio(const float* x, unsigned n) {
    if (n == 0) return 0.f;
    const float a = 0.85f;   // one-pole HP: y = a*(y_prev + x - x_prev)
    float yPrev = 0.f, xPrev = x[0];
    std::vector<float> hp(n);
    for (unsigned i = 0; i < n; ++i) { float y = a * (yPrev + x[i] - xPrev); hp[i] = y; yPrev = y; xPrev = x[i]; }
    const float r = rms(x, n);
    return r > 1e-12f ? rms(hp.data(), n) / r : 0.f;
}

// Build the engine in the FX-loop-isolation configuration (mirrors native_fx_loop_test): master
// reflects ONLY the FX-loop contribution. Input A -> FX A send at 0 dB; FX A return strip at 0 dB;
// dry/moses sends and the always-on generators (siren/sampler) killed so nothing masks the loop.
void configureEngine(InputCore& core) {
    core.setSampleRate(kFs);
    core.applyDefaults();
    core.loadSamples();
    for (P s : { P::SENDS_A_G5, P::SENDS_B_G5, P::SENDS_C_G5, P::SENDS_D_G5 }) setP(core, s, 0.f);
    setP(core, P::SAMPLER_GAIN, 0.f);
    setP(core, P::SIREN_VOLUME, 0.f);
    setP(core, P::SENDS_A_G6, 1.0f);                                       // input A -> FX A send, 0 dB
    setP(core, P::FXA_STRIP_GAIN, InputCore::defaultNorm(P::FXA_STRIP_GAIN)); // FX A return strip, 0 dB
}

struct Render { std::vector<float> mL, mR; };   // the last kMeasureSmp of master, per channel

// Drive `configureEngine` + `map` for kWarmSmp+kMeasureSmp samples, delivering the deterministic input
// in `numFrames`-sized device callbacks through processDeviceBuffer (the REAL desktop step). Captures
// the trailing kMeasureSmp of the master device channels (0 = L, 1 = R). `numOutputs==1` exercises the
// mono-fold path (master is read from channel 0).
Render runRender(const nxhost::ChannelMap& map, int numInputs, int numOutputs, int numFrames) {
    InputCore core; configureEngine(core);
    nxhost::Patchbay pb; pb.setMap(map); pb.resetLoopback();

    const int nCh = std::max(numInputs, numOutputs);
    std::vector<float> ch0(numFrames), ch1(numFrames);
    float* devChans[2] = { ch0.data(), ch1.data() };

    const unsigned total = kWarmSmp + kMeasureSmp;
    Render out; out.mL.reserve(kMeasureSmp); out.mR.reserve(kMeasureSmp);

    unsigned pos = 0;
    while (pos < total) {
        const int F = (int)std::min((unsigned)numFrames, total - pos);
        for (int i = 0; i < F; ++i) { ch0[i] = inSampleL(pos + i); ch1[i] = inSampleR(pos + i); }

        nxhost::processDeviceBuffer(core, pb, devChans, nCh, F, numInputs, numOutputs);

        // After the call the master output has overwritten ch0/ch1 in place (duplex). Capture the tail.
        for (int i = 0; i < F; ++i) {
            const unsigned abs = pos + i;
            if (abs >= kWarmSmp) {
                out.mL.push_back(ch0[i]);
                out.mR.push_back(numOutputs == 1 ? ch0[i] : ch1[i]);
            }
        }
        pos += (unsigned)F;
    }
    return out;
}

// Story 7.8: like runRender, but Input A is sourced from the system-audio capture RING (not the
// device). Each block we push exactly F frames into the ring via pushSystemAudio() and then drain F
// in processDeviceBuffer -> the ring stays balanced (no under/overrun), so Input A carries the fed
// signal. `feed=false` pushes nothing -> the ring underruns -> Input A is silence (the control). The
// engine config is the same FX-loop isolation as runRender, so a fed Input A reaches master via the
// FX A loop; unfed -> master silent. Single variable: whether the ring is fed.
Render runRenderSys(const nxhost::ChannelMap& map, bool feed, int numFrames) {
    InputCore core; configureEngine(core);
    nxhost::Patchbay pb; pb.setMap(map); pb.resetLoopback(); pb.resetSystemAudio();

    std::vector<float> ch0(numFrames, 0.f), ch1(numFrames, 0.f);   // device ins unused by Input A here
    float* devChans[2] = { ch0.data(), ch1.data() };
    std::vector<float> capL(numFrames), capR(numFrames);

    const unsigned total = kWarmSmp + kMeasureSmp;
    Render out; out.mL.reserve(kMeasureSmp); out.mR.reserve(kMeasureSmp);

    unsigned pos = 0;
    while (pos < total) {
        const int F = (int)std::min((unsigned)numFrames, total - pos);
        for (int i = 0; i < F; ++i) { ch0[i] = 0.f; ch1[i] = 0.f; }   // device inputs held silent
        if (feed) {
            for (int i = 0; i < F; ++i) { capL[i] = inSampleL(pos + i); capR[i] = inSampleR(pos + i); }
            pb.pushSystemAudio(capL.data(), capR.data(), (unsigned)F);   // push F, drain F -> balanced
        }
        nxhost::processDeviceBuffer(core, pb, devChans, 2, F, 2, 2);
        for (int i = 0; i < F; ++i) {
            const unsigned abs = pos + i;
            if (abs >= kWarmSmp) { out.mL.push_back(ch0[i]); out.mR.push_back(ch1[i]); }
        }
        pos += (unsigned)F;
    }
    return out;
}

// ── Regression golden (type 2): a compact signature vs a committed file, with tolerance ──────────────
struct Sig { float masterRmsL, masterRmsR, loopRms, hfR; };

std::string goldenPath() {
    const char* dir = std::getenv("NEXUS_GOLDEN_DIR");
    std::string d = dir ? dir : "tools/regression/golden";
    return d + "/desktop_render_golden.txt";
}

bool readGolden(Sig& g) {
    FILE* f = std::fopen(goldenPath().c_str(), "r");
    if (!f) return false;
    char key[64]; float v; int got = 0;
    while (std::fscanf(f, "%63s %f", key, &v) == 2) {
        if      (!std::strcmp(key, "masterRmsL")) { g.masterRmsL = v; ++got; }
        else if (!std::strcmp(key, "masterRmsR")) { g.masterRmsR = v; ++got; }
        else if (!std::strcmp(key, "loopRms"))    { g.loopRms    = v; ++got; }
        else if (!std::strcmp(key, "hfRatio"))    { g.hfR        = v; ++got; }
    }
    std::fclose(f);
    return got == 4;
}

void writeGolden(const Sig& g) {
    FILE* f = std::fopen(goldenPath().c_str(), "w");
    if (!f) { std::printf("  BLESS: cannot open %s for write\n", goldenPath().c_str()); ++g_failures; return; }
    std::fprintf(f, "masterRmsL %.8f\nmasterRmsR %.8f\nloopRms %.8f\nhfRatio %.8f\n",
                 g.masterRmsL, g.masterRmsR, g.loopRms, g.hfR);
    std::fclose(f);
    std::printf("  BLESSED golden -> %s\n", goldenPath().c_str());
}

bool within(const char* name, float got, float want, float tol) {
    const float rel = std::fabs(want) > 1e-9f ? std::fabs(got - want) / std::fabs(want)
                                              : std::fabs(got - want);
    const bool ok = rel <= tol;
    std::printf("    %-11s got=%.6f want=%.6f rel=%.2f%% (tol %.0f%%) %s\n",
                name, got, want, rel * 100.f, tol * 100.f, ok ? "ok" : "DRIFT");
    return ok;
}

} // namespace

int main() {
    const bool bless = std::getenv("NEXUS_BLESS") != nullptr;

    // Maps: WITH loop = the shipped desktop stereo default (FX sends -> LOOP_A/B -> FX returns).
    // WITHOUT loop = the SAME map with the FX-return inputs forced to Silence — the one variable.
    const nxhost::ChannelMap withLoop = nxhost::ChannelMap::desktopStereoDefault();
    nxhost::ChannelMap noLoop = withLoop;
    for (nxhost::InPort p : { nxhost::IN_FXA_RET_L, nxhost::IN_FXA_RET_R,
                              nxhost::IN_FXB_RET_L, nxhost::IN_FXB_RET_R })
        noLoop.in[p] = nxhost::InRoute{ nxhost::SrcKind::Silence, 0, nxhost::LOOP_NONE };

    std::printf("=== desktop render harness (real engine + patchbay + internal loopback) ===\n");

    // ── Vector 1: PRESENCE + single-variable control (2-in/2-out, 128-frame device buffer) ──────────
    std::printf("[V1] presence: FX loop audible, control silent\n");
    Render on  = runRender(withLoop, 2, 2, 128);
    Render off = runRender(noLoop,   2, 2, 128);
    const float onRmsL  = rms(on.mL.data(),  (unsigned)on.mL.size());
    const float onRmsR  = rms(on.mR.data(),  (unsigned)on.mR.size());
    const float offRmsL = rms(off.mL.data(), (unsigned)off.mL.size());
    const float offRmsR = rms(off.mR.data(), (unsigned)off.mR.size());
    std::printf("    WITH loop  rms L=%.6f R=%.6f\n", onRmsL, onRmsR);
    std::printf("    WITHOUT    rms L=%.6f R=%.6f\n", offRmsL, offRmsR);
    check("WITH loop: master non-silent (FX loop audible)", onRmsL > 1e-3f && onRmsR > 1e-3f);
    check("WITHOUT loop: master silent (control)",          offRmsL < 1e-4f && offRmsR < 1e-4f);
    check("loop contribution finite",                       std::isfinite(onRmsL) && std::isfinite(onRmsR));
    // L is driven at 2x R's amplitude, so master L must be audibly louder than R. If this fails the
    // channels have become symmetric and the golden below can no longer catch an L/R transposition.
    check("master L/R asymmetric (L/R swap is golden-detectable)", onRmsL > onRmsR * 1.1f);

    // loopRms: the loop's audible contribution = the delta the single variable makes. WITHOUT is
    // silent, so this ~= onRms, but computing the true per-sample delta keeps the metric honest.
    std::vector<float> delta(on.mL.size());
    for (size_t i = 0; i < on.mL.size(); ++i) delta[i] = on.mL[i] - off.mL[i];
    const float loopRms = rms(delta.data(), (unsigned)delta.size());

    // ── Vector 3: mono-output fold (2-in/1-out) ─────────────────────────────────────────────────────
    std::printf("[V3] mono-output fold: 0.5*(L+R), R not dropped\n");
    Render mono = runRender(withLoop, 2, 1, 128);
    const float monoRms = rms(mono.mL.data(), (unsigned)mono.mL.size());
    std::vector<float> foldRef(on.mL.size());
    for (size_t i = 0; i < on.mL.size(); ++i) foldRef[i] = 0.5f * (on.mL[i] + on.mR[i]);
    const float foldRefRms = rms(foldRef.data(), (unsigned)foldRef.size());
    std::printf("    mono rms=%.6f  0.5*(L+R) rms=%.6f\n", monoRms, foldRefRms);
    check("mono-out: non-silent (R folded in, not dropped)", monoRms > 1e-3f);
    check("mono-out: equals 0.5*(L+R) within 2%",
          std::fabs(monoRms - foldRefRms) <= 0.02f * foldRefRms);

    // ── Vector 4: buffer-size transparency (480-frame, non-128-multiple device buffer) ──────────────
    std::printf("[V4] buffer-size transparency: 480-frame buffer (sub-blocked 128+128+128+96)\n");
    Render big = runRender(withLoop, 2, 2, 480);
    const float bigRmsL = rms(big.mL.data(), (unsigned)big.mL.size());
    std::printf("    480-frame rms L=%.6f  vs 128-frame rms L=%.6f\n", bigRmsL, onRmsL);
    check("480-frame: non-silent + finite", bigRmsL > 1e-3f && std::isfinite(bigRmsL));
    // Settled steady state is block-size-independent; a dropped/spliced tail would shift the level.
    check("480-frame: matches 128-frame level within 5% (no dropped/spliced tail)",
          std::fabs(bigRmsL - onRmsL) <= 0.05f * onRmsL);

    // ── Vector 5: system-audio loopback source reaches Input A through the REAL desktop path ────────
    // Story 7.8. Input A ← SystemLoopback (the capture ring), not a device channel. Fed vs unfed is
    // the single variable; the engine + patchbay + processDeviceBuffer are the real ones. Proves the
    // ring→Input A→engine→master path end-to-end off-device (no JUCE, no WASAPI), so the desktop
    // wiring's audio half is covered before the on-Windows audible check.
    std::printf("[V5] system-audio loopback: fed ring reaches Input A (master audible), unfed silent\n");
    nxhost::ChannelMap sysMap = nxhost::ChannelMap::desktopStereoDefault();
    sysMap.in[nxhost::IN_A_L] = nxhost::InRoute{ nxhost::SrcKind::SystemLoopback, 0, nxhost::LOOP_NONE };
    sysMap.in[nxhost::IN_A_R] = nxhost::InRoute{ nxhost::SrcKind::SystemLoopback, 0, nxhost::LOOP_NONE };
    Render sysFed   = runRenderSys(sysMap, true,  128);
    Render sysUnfed = runRenderSys(sysMap, false, 128);
    const float sysFedRmsL   = rms(sysFed.mL.data(),   (unsigned)sysFed.mL.size());
    const float sysFedRmsR   = rms(sysFed.mR.data(),   (unsigned)sysFed.mR.size());
    const float sysUnfedRmsL = rms(sysUnfed.mL.data(), (unsigned)sysUnfed.mL.size());
    std::printf("    FED    rms L=%.6f R=%.6f\n", sysFedRmsL, sysFedRmsR);
    std::printf("    UNFED  rms L=%.6f\n", sysUnfedRmsL);
    check("sysloop: fed ring -> master non-silent (captured audio reaches Input A)",
          sysFedRmsL > 1e-3f && sysFedRmsR > 1e-3f && std::isfinite(sysFedRmsL));
    check("sysloop: unfed ring -> master silent (control; underrun is silence, not stale)",
          sysUnfedRmsL < 1e-4f);

    // ── Vector 2: REGRESSION signature vs committed golden (bless with NEXUS_BLESS=1) ───────────────
    std::printf("[V2] regression: render signature vs golden\n");
    Sig cur{ onRmsL, onRmsR, loopRms, hfRatio(on.mL.data(), (unsigned)on.mL.size()) };
    if (bless) {
        writeGolden(cur);
    } else {
        Sig g{};
        if (!readGolden(g)) {
            std::printf("  [FAIL] no golden at %s — run NEXUS_BLESS=1 (on aarch64) to create it\n",
                        goldenPath().c_str());
            ++g_failures;
        } else {
            bool ok = true;
            ok &= within("masterRmsL", cur.masterRmsL, g.masterRmsL, 0.03f);
            ok &= within("masterRmsR", cur.masterRmsR, g.masterRmsR, 0.03f);
            ok &= within("loopRms",    cur.loopRms,    g.loopRms,    0.05f);
            ok &= within("hfRatio",    cur.hfR,        g.hfR,        0.05f);
            check("signature within tolerance of golden", ok);
        }
    }

    std::printf("=== %s (%u failures) ===\n", g_failures ? "FAILURES" : "ALL PASS", g_failures);
    return g_failures ? 1 : 0;
}
