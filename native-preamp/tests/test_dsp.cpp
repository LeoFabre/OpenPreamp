// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// Host-side unit tests for the native-preamp DSP headers (no Bela needed).
// Build & run: make -C native-preamp/tests (see the Makefile).
#include "../dsp/Eq13Biquad.hpp"
#include "../dsp/MultibandCompressor.hpp"
#include "../dsp/ParametricEq.h"
#include "../dsp/NoiseGate.hpp"
#include "../dsp/LfoBell.hpp"
#include "../InputCore.h"   // defaultNorm() + param_conv laws (header-only)

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

// ── Tiny assert runner (same spirit as the faceplate's test_layout.py) ───────
static int g_failures = 0;
static std::string g_current;

#define CHECK(cond, msg)                                                        \
    do {                                                                        \
        if (!(cond)) {                                                          \
            std::printf("  FAIL %s: %s\n", g_current.c_str(), (msg));           \
            ++g_failures;                                                       \
        }                                                                       \
    } while (0)

struct TestCase { const char* name; void (*fn)(); };
static std::vector<TestCase>& registry() { static std::vector<TestCase> r; return r; }
struct Reg { Reg(const char* n, void (*f)()) { registry().push_back({n, f}); } };
#define TEST(name)                                                              \
    static void name();                                                         \
    static Reg reg_##name(#name, name);                                         \
    static void name()

// Peak magnitude of a filter's steady-state response to a sine at `hz`.
// Runs 4 periods to settle, then measures the peak over the next 4.
static float probeMag(eq13::BiquadPeakEQ& f, float hz, float fs)
{
    const int   period = static_cast<int>(fs / hz);
    const float w      = 2.f * 3.14159265358979f * hz / fs;
    for (int i = 0; i < period * 8; ++i) f.process(std::sin(w * i));
    float peak = 0.f;
    for (int i = period * 8; i < period * 16; ++i) {
        const float y = std::abs(f.process(std::sin(w * i)));
        if (y > peak) peak = y;
    }
    return peak;
}

// ── Task 1: BiquadPeakEQ dirty-check ────────────────────────────────────────

// A bell at 0 dB gain is mathematically transparent (A = 1 → numerator ==
// denominator). This is what licenses the "skip neutral bands" optimisation in
// MultibandCompressor, so it is asserted rather than assumed.
TEST(biquad_is_transparent_at_0db)
{
    eq13::BiquadPeakEQ f;
    f.setCoeffs(1000.f, 0.707f, 0.f, 44100.f);
    for (int i = 0; i < 512; ++i) {
        const float x = std::sin(0.05f * i) * 0.7f;
        CHECK(std::abs(f.process(x) - x) < 1e-5f, "0 dB bell is not transparent");
    }
}

// REGRESSION: setCoeffs ignored Q in its dirty-check, so a Q change after a
// gain/freq change was silently dropped — the Q knob would do nothing.
TEST(biquad_honours_q_change)
{
    const float fs = 44100.f, hz = 1000.f;

    eq13::BiquadPeakEQ narrow;
    narrow.setCoeffs(hz, 0.707f, 12.f, fs);   // prime the cache
    narrow.setCoeffs(hz, 8.0f,   12.f, fs);   // ONLY Q changes

    eq13::BiquadPeakEQ ref;
    ref.setCoeffs(hz, 8.0f, 12.f, fs);        // same target, fresh object

    // Probe off-centre, where Q actually separates the two responses.
    const float a = probeMag(narrow, hz * 0.5f, fs);
    const float b = probeMag(ref,    hz * 0.5f, fs);
    CHECK(std::abs(a - b) < 1e-3f, "Q change after a cached setCoeffs was dropped");
}

// REGRESSION: setCoeffs also ignored fs. prepare() at a new sample rate with
// unchanged fc/Q/gain would keep stale coefficients.
TEST(biquad_honours_samplerate_change)
{
    eq13::BiquadPeakEQ f;
    f.setCoeffs(1000.f, 2.f, 12.f, 44100.f);
    f.setCoeffs(1000.f, 2.f, 12.f, 96000.f);   // ONLY fs changes

    eq13::BiquadPeakEQ ref;
    ref.setCoeffs(1000.f, 2.f, 12.f, 96000.f);

    const float a = probeMag(f,   1000.f, 96000.f);
    const float b = probeMag(ref, 1000.f, 96000.f);
    CHECK(std::abs(a - b) < 1e-3f, "sample-rate change was dropped by the dirty-check");
}

// ── Master-bus 4-band parametric EQ (2026-11-30) ─────────────────────────────
// These four bells used to live inside the Moses bands (one per band, its centre
// log-mapped inside that band's crossover span). They left the bands to become their
// own module on the master bus, full-range, so the tests moved with them.

// Peak of the left output for a sine at `hz`, after the bands settle.
static float probePeq(ParametricEq& eq, float hz, float fs)
{
    const float w = 2.f * 3.14159265358979f * hz / fs;
    float L[512], R[512];
    float peak = 0.f;
    for (int block = 0; block < 16; ++block) {         // 16 blocks: settle, then measure
        for (int s = 0; s < 512; ++s) L[s] = R[s] = 0.25f * std::sin(w * (block * 512 + s));
        eq.process(L, R, 512);
        if (block >= 8)
            for (int s = 0; s < 512; ++s) peak = std::max(peak, std::abs(L[s]));
    }
    return peak;
}

static float liftDb(ParametricEq& eq, float hz, float fs)
{
    ParametricEq flat;
    flat.setSampleRate(fs);
    return 20.f * std::log10(probePeq(eq, hz, fs) / probePeq(flat, hz, fs));
}

// The param laws and the InputCore defaults land on 100 / 400 / 1600 / 6400 Hz, 0 dB, Q 0.707,
// which is also what a fresh ParametricEq runs at.
TEST(peq_laws_and_defaults)
{
    CHECK(std::abs(param_conv::toPeqFreqHz(0.f) - 20.f)    < 1e-3f, "norm 0 should be 20 Hz");
    CHECK(std::abs(param_conv::toPeqFreqHz(1.f) - 20000.f) < 0.5f,  "norm 1 should be 20 kHz");
    const ParamId f[4] = {ParamId::MASTER_PEQ_B1_FREQ, ParamId::MASTER_PEQ_B2_FREQ,
                          ParamId::MASTER_PEQ_B3_FREQ, ParamId::MASTER_PEQ_B4_FREQ};
    const float want[4] = {100.f, 400.f, 1600.f, 6400.f};
    ParametricEq eq;
    eq.setSampleRate(48000.f);
    for (int b = 0; b < 4; ++b) {
        const float hz = param_conv::toPeqFreqHz(InputCore::defaultNorm(f[b]));
        CHECK(std::abs(hz / want[b] - 1.f) < 1e-3f, "default freq norm is off");
        CHECK(std::abs(eq.bandHz(b) / want[b] - 1.f) < 1e-6f, "ParametricEq default centre is off");
        CHECK(!eq.bandInChain(b), "a fresh band should be out of the chain");
    }
    CHECK(std::abs(param_conv::toPeqQ(InputCore::defaultNorm(ParamId::MASTER_PEQ_B1_Q)) - 0.707f) < 2e-3f,
          "default Q should be 0.707");
    CHECK(param_conv::toPeqGainDb(InputCore::defaultNorm(ParamId::MASTER_PEQ_B1_GAIN)) == 0.f,
          "default gain should be exactly 0 dB");
}

// Flat (or pot-realistic near-zero) gains must be a BIT-EXACT passthrough: every band out.
TEST(peq_flat_is_bit_exact)
{
    ParametricEq eq;
    eq.setSampleRate(44100.f);
    eq.setBandGainDb(0, 0.f);
    eq.setBandGainDb(1, 0.005f);          // what a dragged knob lands on near the centre
    eq.setBandGainDb(2, -0.004f);
    float L[256], R[256], L0[256], R0[256];
    unsigned x = 12345;
    for (int i = 0; i < 256; ++i) {
        x = x * 1103515245u + 12345u;
        L[i] = L0[i] = ((x >> 8) & 0xffff) / 32768.f - 1.f;
        R[i] = R0[i] = -L[i] * 0.5f;
    }
    eq.process(L, R, 256);
    bool same = true;
    for (int i = 0; i < 256; ++i) same &= (L[i] == L0[i] && R[i] == R0[i]);
    CHECK(same, "a flat parametric EQ changed the signal");
}

// A +12 dB / -12 dB bell must lift / cut a sine at its centre by ~12 dB, anywhere in the range.
TEST(peq_boost_and_cut_at_centre)
{
    const float fs = 48000.f;
    const float centres[4] = {60.f, 700.f, 3000.f, 12000.f};
    for (int b = 0; b < 4; ++b) {
        ParametricEq up, down;
        up.setSampleRate(fs);   down.setSampleRate(fs);
        up.setBandFreqHz(b, centres[b]);   up.setBandQ(b, 1.f);   up.setBandGainDb(b, 12.f);
        down.setBandFreqHz(b, centres[b]); down.setBandQ(b, 1.f); down.setBandGainDb(b, -12.f);
        const float u = liftDb(up, centres[b], fs), d = liftDb(down, centres[b], fs);
        CHECK(u > 11.f && u < 12.5f,  "a +12 dB bell did not lift ~12 dB at its centre");
        CHECK(d < -11.f && d > -12.5f, "a -12 dB bell did not cut ~12 dB at its centre");
    }
}

// Moving an ACTIVE band's centre must move the bell (the coefficients follow, not just a field).
TEST(peq_freq_move_follows)
{
    const float fs = 48000.f;
    ParametricEq eq;
    eq.setSampleRate(fs);
    eq.setBandQ(1, 2.f);
    eq.setBandGainDb(1, 12.f);
    eq.setBandFreqHz(1, 1000.f);
    CHECK(liftDb(eq, 1000.f, fs) > 11.f, "bell not at 1 kHz");
    eq.setBandFreqHz(1, 4000.f);
    CHECK(liftDb(eq, 4000.f, fs) > 11.f, "bell did not follow to 4 kHz");
    CHECK(liftDb(eq, 1000.f, fs) < 2.f,  "bell still lifting 1 kHz after the move");
}

// Q must matter: a narrow bell lifts less an octave away than a wide one.
TEST(peq_q_narrows_the_bell)
{
    const float fs = 48000.f;
    ParametricEq wide, narrow;
    for (auto* e : {&wide, &narrow}) { e->setSampleRate(fs); e->setBandFreqHz(2, 1000.f); e->setBandGainDb(2, 12.f); }
    wide.setBandQ(2, 0.5f);
    narrow.setBandQ(2, 8.f);
    CHECK(liftDb(wide, 2000.f, fs) > liftDb(narrow, 2000.f, fs) + 6.f, "Q does not change the bell's width");
}

// Out-of-range or non-finite input must never poison a band (reset clears state, not coefficients).
TEST(peq_setters_clamp)
{
    const float fs = 44100.f;
    ParametricEq eq;
    eq.setSampleRate(fs);
    eq.setBandQ(0, 0.f);                       // would make alpha infinite
    eq.setBandGainDb(0, 6.f);
    eq.setBandGainDb(1, 1e9f);
    eq.setBandFreqHz(2, 1e9f);
    eq.setBandGainDb(2, 6.f);
    eq.setBandFreqHz(3, std::nanf(""));        // ignored: keeps its 6400 Hz
    eq.setBandQ(3, std::nanf(""));
    eq.setBandGainDb(3, std::nanf(""));
    CHECK(std::abs(eq.bandHz(2) - 20000.f) < 1e-3f, "an absurd centre should clamp to 20 kHz");
    CHECK(std::abs(eq.bandHz(3) - 6400.f)  < 1e-3f, "a NaN centre should be ignored");
    CHECK(!eq.bandInChain(3), "a NaN gain should be ignored");
    CHECK(std::isfinite(probePeq(eq, 100.f, fs)) && std::isfinite(probePeq(eq, 15000.f, fs)),
          "out-of-range setters produced non-finite audio");
    CHECK(liftDb(eq, 1000.f, fs) < 12.5f, "an absurd gain was not clamped to +12 dB");
}

// The centre is held below 0.46 * fs (RBJ stability) — a no-op at 44.1/48 kHz — and the
// REQUESTED centre comes back when the rate allows it.
TEST(peq_nyquist_hold_tracks_the_rate)
{
    ParametricEq eq;
    eq.setSampleRate(44100.f);
    eq.setBandFreqHz(3, 20000.f);
    CHECK(std::abs(eq.bandHz(3) - 20000.f) < 1e-3f, "the hold must not bite at 44.1 kHz");
    eq.setSampleRate(32000.f);
    CHECK(std::abs(eq.bandHz(3) - 0.46f * 32000.f) < 1e-2f, "the hold must bite below 43.5 kHz");
    eq.setBandGainDb(3, 12.f);
    CHECK(std::isfinite(probePeq(eq, 14000.f, 32000.f)), "a held band produced non-finite audio");
    eq.setSampleRate(48000.f);
    CHECK(std::abs(eq.bandHz(3) - 20000.f) < 1e-3f, "the requested centre did not come back");
}

// ── Input noise gate (story 2.4) ─────────────────────────────────────────────

static nx::NoiseGate makeGate(float fs, float thrDb, float rangeDb, float atkMs, float holdMs, float relMs)
{
    nx::NoiseGate g;
    g.setSampleRate(fs);
    g.setThresholdDb(thrDb); g.setRangeDb(rangeDb);
    g.setAttackMs(atkMs); g.setHoldMs(holdMs); g.setReleaseMs(relMs);
    g.reset();
    return g;
}

// Runs `seconds` of a sine of amplitude `amp` (dBFS peak) through the gate; returns the last gain.
static float runSine(nx::NoiseGate& g, float fs, float hz, float ampDb, float seconds, int* flips = nullptr)
{
    const float a = std::pow(10.f, ampDb / 20.f), w = 2.f * 3.14159265f * hz / fs;
    const unsigned n = (unsigned)(seconds * fs);
    static unsigned t = 0;
    bool was = g.isOpen();
    for (unsigned i = 0; i < n; i += 16) {
        float x[16], y[16];
        for (int k = 0; k < 16; ++k) x[k] = a * std::sin(w * (float)(t++));
        g.process(x, nullptr, y, nullptr, 16);
        if (flips && g.isOpen() != was) { ++*flips; was = g.isOpen(); }
    }
    return g.gain();
}

// Below the threshold the gate closes to the range floor; above it, it opens fully.
TEST(gate_closes_below_and_opens_above_threshold)
{
    const float fs = 48000.f;
    nx::NoiseGate g = makeGate(fs, -40.f, 60.f, 1.f, 50.f, 100.f);
    const float closed = runSine(g, fs, 200.f, -60.f, 2.f);
    CHECK(!g.isOpen(), "a -60 dB signal should leave a -40 dB gate closed");
    CHECK(std::abs(20.f * std::log10(closed + 1e-12f) + 60.f) < 1.f, "closed gain should sit on the 60 dB range floor");
    const float open = runSine(g, fs, 200.f, -20.f, 0.05f);
    CHECK(g.isOpen() && open > 0.99f, "a -20 dB signal should open the gate fully within 50 ms (1 ms attack)");
}

// A signal hovering INSIDE the hysteresis band (threshold -2 dB) must not chatter once open:
// it is above the close level, so the gate stays open, whatever the zero crossings do.
TEST(gate_does_not_chatter_at_the_threshold)
{
    const float fs = 48000.f;
    nx::NoiseGate g = makeGate(fs, -30.f, 80.f, 1.f, 20.f, 100.f);
    runSine(g, fs, 80.f, -20.f, 0.2f);                 // open it
    int flips = 0;
    runSine(g, fs, 80.f, -32.f, 3.f, &flips);          // 2 dB under the threshold, inside the 4 dB band
    CHECK(flips == 0, "the gate chattered on a low note hovering just under its threshold");
    CHECK(g.isOpen(), "a signal inside the hysteresis band should keep the gate open");
}

// RANGE 0 dB = the gate never attenuates, even closed.
TEST(gate_range_zero_is_transparent)
{
    const float fs = 48000.f;
    nx::NoiseGate g = makeGate(fs, -20.f, 0.f, 1.f, 0.f, 5.f);
    float x[256], y[256];
    for (int i = 0; i < 256; ++i) x[i] = 0.001f * std::sin(0.05f * i);
    for (int r = 0; r < 40; ++r) g.process(x, nullptr, y, nullptr, 256);
    bool same = true;
    for (int i = 0; i < 256; ++i) same &= std::abs(y[i] - x[i]) < 1e-9f;
    CHECK(same, "a 0 dB range gate changed the signal");
}

// Stereo inputs are linked: a loud LEFT opens the gate for the quiet RIGHT too (same gain).
TEST(gate_stereo_is_linked)
{
    const float fs = 48000.f;
    nx::NoiseGate g = makeGate(fs, -40.f, 80.f, 1.f, 50.f, 100.f);
    float L[256], R[256], oL[256], oR[256];
    for (int r = 0; r < 40; ++r) {
        for (int i = 0; i < 256; ++i) { L[i] = 0.3f * std::sin(0.03f * (r * 256 + i)); R[i] = 1e-4f; }
        g.process(L, R, oL, oR, 256);
    }
    CHECK(std::abs(oR[255] / R[255] - g.gain()) < 1e-6f && g.gain() > 0.99f, "right side not gated with the left");
}

// Hold: after the signal drops, the gate stays fully open for the hold time, then releases.
TEST(gate_holds_then_releases)
{
    const float fs = 48000.f;
    nx::NoiseGate g = makeGate(fs, -40.f, 80.f, 1.f, 200.f, 50.f);
    runSine(g, fs, 200.f, -10.f, 0.1f);
    runSine(g, fs, 200.f, -90.f, 0.1f);                // 100 ms of near silence: still holding
    CHECK(g.isOpen() && g.gain() > 0.99f, "the gate released before its 200 ms hold");
    runSine(g, fs, 200.f, -90.f, 0.6f);                // hold over, 50 ms release long done
    CHECK(!g.isOpen() && g.gain() < 1e-3f, "the gate did not close after hold + release");
}

// ── Reverb LFO filter (nx::LfoBell) ──────────────────────────────────────────

// Peak gain (dB) of a stereo LfoBell at `hz`, with the LFO frozen (depth 0), measured after settling.
static float lfoBellGainDb(nx::LfoBell& f, float fs, float hz)
{
    const float w = 2.f * 3.14159265f * hz / fs;
    float peak = 0.f;
    unsigned t = 0;
    for (int b = 0; b < 4000; ++b) {
        float x[16], y[16], yr[16];
        for (int k = 0; k < 16; ++k) x[k] = 0.1f * std::sin(w * (float)(t++));
        f.process(x, x, y, yr, 16);
        if (b >= 3000) for (int k = 0; k < 16; ++k) peak = std::max(peak, std::abs(y[k]));
    }
    return 20.f * std::log10(peak / 0.1f);
}

TEST(lfo_bell_laws_and_defaults)
{
    using namespace param_conv;
    const auto d = [](ParamId id) { return InputCore::defaultNorm(id); };
    CHECK(d(ParamId::VERB_LFO_ENABLED) == 0.f, "the LFO filter must default OFF");
    CHECK(std::abs(toVerbLfoFreqHz(d(ParamId::VERB_LFO_FREQ)) - 1000.f) < 1.f, "default centre 1 kHz");
    CHECK(std::abs(toVerbLfoQ(d(ParamId::VERB_LFO_RES)) - 2.f) < 0.01f, "default Q 2");
    CHECK(std::abs(toVerbLfoGainDb(d(ParamId::VERB_LFO_GAIN)) - 9.f) < 0.01f, "default +9 dB");
    CHECK(std::abs(toVerbLfoDepthOct(d(ParamId::VERB_LFO_DEPTH)) - 1.f) < 1e-4f, "default 1 octave");
    CHECK(std::abs(toVerbLfoRateHz(d(ParamId::VERB_LFO_RATE)) - 0.5f) < 0.005f, "default 0.5 Hz");
    CHECK(std::abs(toVerbLfoFreqHz(0.f) - 50.f) < 0.01f && std::abs(toVerbLfoFreqHz(1.f) - 8000.f) < 1.f, "freq law 50..8000 Hz");
    CHECK(std::abs(toVerbLfoRateHz(1.f) - 20.f) < 0.01f, "rate law tops at 20 Hz");
}

// Off and never enabled: not active, so InputCore never calls it (bit-exact by construction).
TEST(lfo_bell_off_is_inactive)
{
    nx::LfoBell f; f.setSampleRate(48000.f);
    CHECK(!f.active(), "a never-enabled LFO bell must not be active");
}

// With the LFO frozen, it is a plain bell: +9 dB at the centre, ~0 dB two decades away.
TEST(lfo_bell_boosts_at_centre)
{
    const float fs = 48000.f;
    nx::LfoBell f; f.setSampleRate(fs);
    f.setCentreHz(1000.f); f.setQ(2.f); f.setGainDb(9.f); f.setDepthOct(0.f); f.setEnabled(true);
    CHECK(std::abs(lfoBellGainDb(f, fs, 1000.f) - 9.f) < 0.3f, "centre gain should be +9 dB");
    nx::LfoBell g; g.setSampleRate(fs);
    g.setCentreHz(1000.f); g.setQ(2.f); g.setGainDb(9.f); g.setDepthOct(0.f); g.setEnabled(true);
    CHECK(std::abs(lfoBellGainDb(g, fs, 60.f)) < 0.3f, "60 Hz should be untouched by a 1 kHz Q 2 bell");
}

// The LFO sweeps the centre by +-depth octaves: over one period it reaches both ends.
TEST(lfo_bell_sweeps_depth_octaves)
{
    const float fs = 48000.f;
    nx::LfoBell f; f.setSampleRate(fs);
    f.setCentreHz(1000.f); f.setDepthOct(1.f); f.setRateHz(2.f); f.setEnabled(true);
    float lo = 1e9f, hi = 0.f, x[16] = {}, y[16], yr[16];
    for (int b = 0; b < (int)(fs / 16); ++b) {      // 1 s = 2 periods
        f.process(x, x, y, yr, 16);
        lo = std::min(lo, f.centreNowHz()); hi = std::max(hi, f.centreNowHz());
    }
    CHECK(std::abs(lo - 500.f) < 5.f && std::abs(hi - 2000.f) < 20.f, "1 octave depth should sweep 500..2000 Hz");
}

// Turning it off glides to 0 dB, then it leaves the path and forgets its state.
TEST(lfo_bell_off_glides_out_then_bypasses)
{
    const float fs = 48000.f;
    nx::LfoBell f; f.setSampleRate(fs); f.setEnabled(true);
    float x[16], y[16], yr[16];
    for (int k = 0; k < 16; ++k) x[k] = 0.1f * std::sin(0.13f * k);
    for (int b = 0; b < 300; ++b) f.process(x, x, y, yr, 16);
    f.setEnabled(false);
    CHECK(f.active(), "it must stay in the path while it glides out (no click)");
    int blocks = 0;
    while (f.active() && blocks < 10000) { f.process(x, x, y, yr, 16); ++blocks; }
    CHECK(!f.active(), "the LFO bell never left the path after being switched off");
    CHECK(blocks * 16 < (int)(0.5f * fs), "the glide out should take well under 500 ms");
}

int main()
{
    for (const auto& t : registry()) {
        g_current = t.name;
        const int before = g_failures;
        t.fn();
        if (g_failures == before) std::printf("  ok  %s\n", t.name);
    }
    if (g_failures) {
        std::printf("\n%d FAILURE(S)\n", g_failures);
        return 1;
    }
    std::printf("\nALL OK (%zu tests)\n", registry().size());
    return 0;
}
