// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// Host proofs for the Larsen KILLER (policy: pool, lifecycle) and the
// FR-16 acceptance target. Story 2.2.
// Spec: docs/superpowers/specs/2026-07-22-larsen-feedback-killer-design.md
#include "../../native-preamp/dsp/LarsenKiller.hpp"
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <cstring>

static int failures = 0;
static void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok:  " : "FAIL:", what);
    if (!ok) ++failures;
}

// Drives `k` with a sum of sines for `seconds`, in 16-frame blocks.
// Returns the RMS of the OUTPUT over the final 100 ms.
static double drive(nx::LarsenKiller& k, const float* freqs, int nf,
                    float amp, float seconds, float fs) {
    const int blocks = (int)(seconds * fs) / 16;
    const int tailBlocks = (int)(0.1f * fs) / 16;
    double acc = 0.0; int accN = 0;
    int n = 0;
    for (int b = 0; b < blocks; ++b) {
        float buf[16];
        for (int i = 0; i < 16; ++i, ++n) {
            float s = 0.f;
            for (int f = 0; f < nf; ++f)
                s += amp * std::sin(6.283185307f * freqs[f] * (float)n / fs);
            buf[i] = s;
        }
        k.process(buf, 16);
        if (b >= blocks - tailBlocks)
            for (int i = 0; i < 16; ++i) { acc += (double)buf[i] * buf[i]; ++accN; }
    }
    return accN ? std::sqrt(acc / accN) : 0.0;
}

// As drive(), but tone j only enters at j*stagger seconds and then stays --
// modes reaching the feedback threshold one at a time, as a real room does.
static void driveStaggered(nx::LarsenKiller& k, const float* freqs, int nf,
                           float amp, float stagger, float seconds, float fs) {
    const int blocks = (int)(seconds * fs) / 16;
    int n = 0;
    for (int b = 0; b < blocks; ++b) {
        float buf[16];
        for (int i = 0; i < 16; ++i, ++n) {
            const float t = (float)n / fs;
            float s = 0.f;
            for (int f = 0; f < nf; ++f)
                if (t >= (float)f * stagger)
                    s += amp * std::sin(6.283185307f * freqs[f] * (float)n / fs);
            buf[i] = s;
        }
        k.process(buf, 16);
    }
}

// STEREO driver (inputs A/B): feeds L and R their own amplitude of the same tone set, through
// processStereo() in 16-frame blocks. Returns the tail-100 ms RMS of EACH output channel, so a test
// can prove a notch reached both L and R (or that an L-only feedback was still detected on the sum).
static void driveStereo(nx::LarsenKiller& k, const float* freqs, int nf,
                        float ampL, float ampR, float seconds, float fs,
                        double* outRmsL, double* outRmsR) {
    const int blocks = (int)(seconds * fs) / 16;
    const int tailBlocks = (int)(0.1f * fs) / 16;
    double accL = 0.0, accR = 0.0; int accN = 0;
    int n = 0;
    for (int b = 0; b < blocks; ++b) {
        float L[16], R[16];
        for (int i = 0; i < 16; ++i, ++n) {
            float sL = 0.f, sR = 0.f;
            for (int f = 0; f < nf; ++f) {
                const float ph = std::sin(6.283185307f * freqs[f] * (float)n / fs);
                sL += ampL * ph; sR += ampR * ph;
            }
            L[i] = sL; R[i] = sR;
        }
        k.processStereo(L, R, 16);
        if (b >= blocks - tailBlocks)
            for (int i = 0; i < 16; ++i) { accL += (double)L[i]*L[i]; accR += (double)R[i]*R[i]; ++accN; }
    }
    if (outRmsL) *outRmsL = accN ? std::sqrt(accL / accN) : 0.0;
    if (outRmsR) *outRmsR = accN ? std::sqrt(accR / accN) : 0.0;
}

// Deterministic white-ish noise (xorshift32 -> [-a, a]).
static float noiseSample(uint32_t& st, float a) {
    st ^= st << 13; st ^= st >> 17; st ^= st << 5;
    return a * ((float)(st >> 8) * (1.f / 8388608.f) - 1.f);
}

int main() {
    const float fs = 48000.f;

    std::printf("=== pool: allocation and progressive depth ===\n");
    {
        nx::LarsenKiller k;
        k.setSampleRate(fs);
        const float f[1] = { 1000.f };
        drive(k, f, 1, 0.3f, 1.0f, fs);
        check(k.activeCount() == 1, "a single sustained tone allocates ONE notch");
        check(std::fabs(k.notchFreq(0) - 1000.f) < 10.f,
              "the notch lands on the measured frequency");
        check(k.notchDepthDb(0) <= -12.f,
              "depth reaches at least -12 dB after 1 s");
        check(k.notchDepthDb(0) >= -18.f,
              "depth is capped at the configured maximum");
    }

    std::printf("\n=== pool: coalescing ===\n");
    {
        nx::LarsenKiller k;
        k.setSampleRate(fs);
        const float f[1] = { 1000.f };
        drive(k, f, 1, 0.3f, 3.0f, fs);
        check(k.activeCount() == 1,
              "a tenacious tone DEEPENS one notch, it does not consume the pool");
    }

    std::printf("\n=== pool: eviction ===\n");
    {
        nx::LarsenKiller k;
        k.setSampleRate(fs);
        // Five well-separated tones, each ringing up 1.5 s after the last and
        // then STAYING -- which is how a room actually goes: modes reach the
        // feedback threshold one at a time, not in a chord.
        //
        // They are deliberately NOT introduced simultaneously. Driven together
        // instead, five spread tones measure +10.33 dB emergence -- ABOVE the
        // most aggressive 8 dB threshold, so emergence alone does NOT reject
        // the chord; it is the frequency-stability gate (+-0.5 % across the
        // confirmation window) that rejects it, not emergence. Driving them
        // simultaneously tests that rejection path, not the pool's eviction,
        // and no amount of extra drive time changes it (verified at 6 s:
        // still 0). The assertion below is the contract and is unchanged.
        const float f[5] = { 300.f, 700.f, 1600.f, 3200.f, 6000.f };
        driveStaggered(k, f, 5, 0.3f, 1.5f, 9.0f, fs);
        check(k.activeCount() == nx::kLarsenNotches,
              "the pool saturates at 4 notches, it does not overflow");
    }

    // --- measured behaviour (reported, not asserted here) --------------------
    // The onset -> -12 dB latency is the number a later task gates on
    // (>= 12 dB within 500 ms), so it is measured explicitly rather than
    // inferred from the 1 s check above.
    std::printf("\n=== measured: onset -> depth, 1 kHz ===\n");
    {
        nx::LarsenKiller k;
        k.setSampleRate(fs);
        int b6 = -1, b12 = -1, b18 = -1;
        const int blocks = (int)(2.0f * fs) / 16;
        int n = 0;
        for (int b = 0; b < blocks; ++b) {
            float buf[16];
            for (int i = 0; i < 16; ++i, ++n)
                buf[i] = 0.3f * std::sin(6.283185307f * 1000.f * (float)n / fs);
            k.process(buf, 16);
            const float d = k.notchDepthDb(0);
            if (b6  < 0 && d <= -6.f + 1e-3f)  b6  = b;
            if (b12 < 0 && d <= -12.f)         b12 = b;
            if (b18 < 0 && d <= -17.99f)       b18 = b;
        }
        const double msPerBlock = 16000.0 / fs;
        std::printf("  allocation (-6 dB) at %.1f ms\n",  b6  < 0 ? -1.0 : b6  * msPerBlock);
        std::printf("  -12 dB reached at    %.1f ms\n",   b12 < 0 ? -1.0 : b12 * msPerBlock);
        std::printf("  -18 dB reached at    %.1f ms\n",   b18 < 0 ? -1.0 : b18 * msPerBlock);
        std::printf("  notch centre %.2f Hz (driven 1000.00 Hz, err %+.2f Hz / %+.3f %%)\n",
                    k.notchFreq(0), k.notchFreq(0) - 1000.f,
                    (k.notchFreq(0) - 1000.f) / 10.f);
        check(b12 >= 0 && b12 * msPerBlock <= 500.0,
              "-12 dB is reached within 500 ms of onset (the FR-16 budget)");
    }

    std::printf("\n=== measured: multi-tone notch placement ===\n");
    {
        nx::LarsenKiller k;
        k.setSampleRate(fs);
        const float f[5] = { 300.f, 700.f, 1600.f, 3200.f, 6000.f };
        driveStaggered(k, f, 5, 0.3f, 1.5f, 9.0f, fs);
        std::printf("  active = %u\n", k.activeCount());
        for (unsigned i = 0; i < nx::kLarsenNotches; ++i)
            std::printf("  notch %u: %8.2f Hz  %6.2f dB\n",
                        i, k.notchFreq(i), k.notchDepthDb(i));
    }

    std::printf("\n=== idle: bit-transparency ===\n");
    {
        // The module's headline property. Noise has no emergent band, so no
        // notch is ever allocated and the buffer must come back untouched --
        // bit-identical, not "close".
        nx::LarsenKiller k;
        k.setSampleRate(fs);
        uint32_t st = 0x12345678u;
        bool identical = true;
        const int blocks = (int)(1.0f * fs) / 16;
        for (int b = 0; b < blocks; ++b) {
            float buf[16], ref[16];
            for (int i = 0; i < 16; ++i) { buf[i] = noiseSample(st, 0.3f); ref[i] = buf[i]; }
            k.process(buf, 16);
            if (std::memcmp(buf, ref, sizeof buf) != 0) identical = false;
        }
        check(k.activeCount() == 0, "noise allocates no notch (nothing emergent)");
        check(identical, "output is BIT-IDENTICAL to input while no notch is allocated");
    }

    std::printf("\n=== negative: five SIMULTANEOUS tones are a chord, not feedback ===\n");
    {
        // The inverse of the staggered eviction case. Five spread tones present
        // at once mask each other -- best emergence ~+10.3 dB, under the 11.5 dB
        // default threshold. Notching a chord would be a broken feedback killer.
        nx::LarsenKiller k;
        k.setSampleRate(fs);
        const float f[5] = { 300.f, 700.f, 1600.f, 3200.f, 6000.f };
        drive(k, f, 5, 0.3f, 6.0f, fs);
        check(k.activeCount() == 0,
              "five simultaneous spread tones produce ZERO notches");
    }

    std::printf("\n=== clearAll() and reset(): the operator's only controls besides on/off ===\n");
    {
        // No per-notch veto: clearAll() (and reset(), which is clearAll() plus
        // zeroing blockCount_) are the only ways an operator can intervene on
        // an already-allocated notch.
        nx::LarsenKiller k;
        k.setSampleRate(fs);
        const float f[1] = { 1000.f };
        drive(k, f, 1, 0.3f, 1.0f, fs);
        check(k.activeCount() == 1, "notch allocated");

        k.clearAll();
        check(k.activeCount() == 0, "clearAll() drops every notch");
        drive(k, f, 1, 0.3f, 1.0f, fs);
        check(k.activeCount() == 1, "after clearAll() the same tone is notched again");
        k.reset();
        check(k.activeCount() == 0, "reset() drops every notch");
    }

    std::printf("\n=== autoRelease ===\n");
    {
        // OFF by default: a notch does NOT release when the feedback stops --
        // it stopped BECAUSE of the notch (header decision 1).
        nx::LarsenKiller k;
        k.setSampleRate(fs);
        const float f[1] = { 1000.f };
        drive(k, f, 1, 0.3f, 1.5f, fs);
        check(k.activeCount() == 1, "notch allocated");
        const float z[1] = { 1000.f };
        drive(k, z, 1, 0.0f, 3.0f, fs);        // silence
        check(k.activeCount() == 1, "autoReleaseSec = 0: the notch HOLDS through silence");

        nx::LarsenKiller k2;
        k2.setSampleRate(fs);
        nx::LarsenKiller::Config c;
        c.autoReleaseSec = 0.5f;
        k2.setConfig(c);
        drive(k2, f, 1, 0.3f, 1.5f, fs);
        check(k2.activeCount() == 1, "notch allocated with autoRelease armed");
        drive(k2, z, 1, 0.0f, 2.0f, fs);       // silence, > 0.5 s + ramp
        check(k2.activeCount() == 0, "autoReleaseSec = 0.5: the notch releases and frees its slot");
    }

    std::printf("\n=== setConfig reaches SETTLED notches ===\n");
    {
        nx::LarsenKiller k;
        k.setSampleRate(fs);
        // The tone must STOP before the config changes. A sustained tone keeps
        // re-confirming, and each re-confirmation re-targets the notch through
        // the coalescing path -- which would mask the bug entirely. The real
        // case is a notch that is settled and no longer being re-confirmed.
        const float f[1] = { 1000.f };
        drive(k, f, 1, 0.3f, 1.5f, fs);
        drive(k, f, 1, 0.0f, 0.5f, fs);        // silence: the notch settles for good
        check(k.notchDepthDb(0) <= -17.99f, "notch is settled at the -18 dB maximum");

        nx::LarsenKiller::Config deep;
        deep.maxDepthDb = -30.f;
        k.setConfig(deep);
        drive(k, f, 1, 0.0f, 1.0f, fs);        // still silent: only setConfig can move it
        std::printf("  after maxDepthDb -> -30: %.2f dB\n", k.notchDepthDb(0));
        check(k.notchDepthDb(0) <= -29.9f,
              "a settled notch re-targets to a NEWLY DEEPER maximum");

        nx::LarsenKiller::Config shallow;
        shallow.maxDepthDb = -6.f;
        k.setConfig(shallow);
        drive(k, f, 1, 0.0f, 1.0f, fs);
        std::printf("  after maxDepthDb -> -6:  %.2f dB\n", k.notchDepthDb(0));
        check(k.notchDepthDb(0) >= -6.5f,
              "a settled notch re-targets to a NEWLY SHALLOWER maximum");
    }

    std::printf("\n=== coalescing actually coalesces (not just a slot count) ===\n");
    {
        // activeCount() == 1 alone passes against an implementation with NO
        // coalescing at all. What distinguishes it: a re-confirmation must
        // DEEPEN the existing notch, never restart it at the -6 dB allocation
        // depth. So once the notch is at maximum it must STAY there.
        nx::LarsenKiller k;
        k.setSampleRate(fs);
        float worstAfterSettle = -100.f;
        int n = 0;
        const int blocks = (int)(4.0f * fs) / 16;
        const int settleBlocks = (int)(1.5f * fs) / 16;
        for (int b = 0; b < blocks; ++b) {
            float buf[16];
            for (int i = 0; i < 16; ++i, ++n)
                buf[i] = 0.3f * std::sin(6.283185307f * 1000.f * (float)n / fs);
            k.process(buf, 16);
            if (b >= settleBlocks && k.notchDepthDb(0) > worstAfterSettle)
                worstAfterSettle = k.notchDepthDb(0);
        }
        std::printf("  shallowest depth after settling: %.2f dB (active %u, %.2f Hz)\n",
                    worstAfterSettle, k.activeCount(), k.notchFreq(0));
        check(k.activeCount() == 1, "one notch, not a consumed pool");
        check(worstAfterSettle <= -17.9f,
              "re-confirmation DEEPENS the notch; it is never restarted at -6 dB");
        check(std::fabs(k.notchFreq(0) - 1000.f) < 10.f,
              "the coalesced notch tracks the driven tone");
    }

    std::printf("\n=== eviction: a saturated pool does not thrash ===\n");
    {
        // A -18 dB notch on a live mode replaced by a -6 dB notch elsewhere
        // brings that mode back ~12 dB louder for ~100 ms. With more modes than
        // slots that repeats forever. A notch at (or near) full depth is doing
        // real work and must not be sacrificed.
        nx::LarsenKiller k;
        k.setSampleRate(fs);
        // The 5th tone is LOUDER (0.6 vs 0.3). At 0.3 it never clears the
        // emergence threshold and no eviction is attempted at all, so the
        // scenario would prove nothing; at 0.6 it is confirmed and -- before
        // this fix -- evicted the 300 Hz notch sitting at a full -18 dB.
        const float f[5] = { 300.f, 700.f, 1600.f, 3200.f, 6000.f };
        const float a[5] = { 0.3f, 0.3f, 0.3f, 0.3f, 0.6f };
        float prevF[nx::kLarsenNotches] = {};
        float prevD[nx::kLarsenNotches] = {};
        int thrash = 0;
        int n = 0;
        const int blocks = (int)(14.0f * fs) / 16;
        for (int b = 0; b < blocks; ++b) {
            float buf[16];
            for (int i = 0; i < 16; ++i, ++n) {
                const float t = (float)n / fs;
                float s = 0.f;
                for (int j = 0; j < 5; ++j)
                    if (t >= (float)j * 1.5f) s += a[j] * std::sin(6.283185307f * f[j] * (float)n / fs);
                buf[i] = s;
            }
            k.process(buf, 16);
            for (unsigned i = 0; i < nx::kLarsenNotches; ++i) {
                const float nf = k.notchFreq(i), nd = k.notchDepthDb(i);
                // A slot that was at (near) full depth and has jumped to a
                // different frequency was evicted while still doing its job.
                if (prevD[i] <= -17.f && prevF[i] > 0.f && nf > 0.f &&
                    std::fabs(nf - prevF[i]) > prevF[i] * 0.05f) ++thrash;
                prevF[i] = nf; prevD[i] = nd;
            }
        }
        std::printf("  active = %u, full-depth evictions = %d\n", k.activeCount(), thrash);
        for (unsigned i = 0; i < nx::kLarsenNotches; ++i)
            std::printf("  notch %u: %8.2f Hz  %6.2f dB\n", i, k.notchFreq(i), k.notchDepthDb(i));
        check(k.activeCount() == nx::kLarsenNotches, "the pool saturates at 4 notches");
        check(thrash == 0,
              "no notch at full depth is evicted (hysteresis + hold-down hold)");
    }

    std::printf("\n=== non-finite input guard: NaN/+-inf must not latch the recursive state ===\n");
    {
        // 24 band-pass filters, 48 envelope followers and up to 4 notch
        // biquads are all recursive state. A single non-finite sample that
        // reaches any of them propagates forever -- there is no decay path
        // back to finite. Feed the poison onto a module that already has a
        // notch alive (not a fresh one), then prove the module both stays
        // finite AND keeps working afterwards.
        nx::LarsenKiller k;
        k.setSampleRate(fs);
        const float f[1] = { 1000.f };
        drive(k, f, 1, 0.3f, 1.0f, fs);
        check(k.activeCount() == 1, "a notch is live before the poison lands");

        // One block containing a real NaN, +inf and -inf, mixed with
        // otherwise-ordinary signal.
        float poison[16];
        int n = 0;
        for (int i = 0; i < 16; ++i, ++n)
            poison[i] = 0.3f * std::sin(6.283185307f * 1000.f * (float)n / fs);
        poison[3]  = std::nanf("");
        poison[9]  = INFINITY;
        poison[12] = -INFINITY;
        k.process(poison, 16);

        // Ordinary signal afterwards: every output sample must be finite.
        bool allFinite = true;
        const int blocks = (int)(0.5f * fs) / 16;
        for (int b = 0; b < blocks; ++b) {
            float buf[16];
            for (int i = 0; i < 16; ++i, ++n)
                buf[i] = 0.3f * std::sin(6.283185307f * 1000.f * (float)n / fs);
            k.process(buf, 16);
            for (int i = 0; i < 16; ++i)
                if (!std::isfinite(buf[i])) allFinite = false;
        }
        check(allFinite, "every output sample is finite after the poisoned block");

        // The module must still WORK, not just be quiet: a fresh tone on a
        // different frequency must still be able to allocate a notch. A
        // module that "survived" by going permanently inert (e.g. clamped
        // to always-zero state, or a dead estimator) would pass the finite
        // check above without actually recovering.
        k.clearAll();
        const float f2[1] = { 2000.f };
        drive(k, f2, 1, 0.3f, 1.0f, fs);
        check(k.activeCount() == 1,
              "the killer can still allocate a notch on fresh signal after the poison");
        check(k.notchDepthDb(0) <= -12.f,
              "the recovered notch still deepens normally");
    }

    std::printf("\n=== AC: FR-16 -- >=12 dB within <=500 ms ===\n");
    {
        // Selectivity companion (Finding 1): FR-16 has two halves -- suppress
        // the tone AND leave programme material alone. A killer that reacted
        // to confirmation with a broadband cut (e.g. -18 dB on everything)
        // would pass every assertion above: they only ever compare in-band
        // energy to in-band energy at the tone. oobHz is a second band, one
        // octave away.
        // Direction is whichever octave stays inside the 150-8072 Hz analysis
        // range; only the 7 kHz probe has to go down (14 kHz is out of range).
        //
        // NOT measured by re-filtering the SAME tone+noise signal at oobHz:
        // tried that first and it does not isolate selectivity at all. A
        // moderate-Q 100 Hz-wide band-pass one octave from a STRONGLY
        // suppressed coherent tone still passes a measurable amount of that
        // tone through its skirt, and because the tone is 25x (28 dB) louder
        // than the noise floor, the leaked tone -- not the genuine noise
        // floor -- dominates the oob reading in both passes. The on/off
        // ratio of that leak then just reproduces the SAME in-band
        // suppression number, scaled down by a fixed filter-skirt factor:
        // measured -11..-16 dB "oob deltas" that track the -12..-18 dB
        // in-band `supp` figures almost 1:1, for the real, narrow-notch (see
        // git history / task report for the numbers). That is the
        // measurement re-reading itself through a leak, not a selectivity
        // proof, and it would fail an honest killer as readily as a
        // sabotaged one -- useless as a discriminator.
        // So the selectivity phase below instead feeds GENUINE independent
        // content: noise only, no tone at all, through the settled notch
        // left over from the suppression pass above, compared against the
        // identical unprocessed noise. No coherent tone means no leakage to
        // confound the reading, and a pure-noise stimulus is not spectrally
        // isolated enough to itself register as emergent (see the
        // bit-transparency test above), so it does not allocate a second
        // notch.
        const float probes[] = { 150.f, 1000.f, 3000.f, 7000.f };
        const float oobHz[]  = { 300.f, 2000.f, 6000.f, 3500.f };
        for (int p = 0; p < 4; ++p) {
            const float f0  = probes[p];
            const float fob = oobHz[p];
            nx::LarsenKiller k;
            k.setSampleRate(fs);

            // Measurement filter: a band-pass at the tone, used identically on
            // both runs so it cancels out of the ratio.
            //
            // CONSTANT BANDWIDTH, not constant Q. A fixed Q=20 band-pass has a
            // settling time tau ~ Q/(pi*f0) that grows as f0 falls: 6.4 ms at
            // 1 kHz but 42 ms at 150 Hz -- comparable to the 50 ms measurement
            // window itself. It therefore carries pre-suppression energy into
            // the window and under-reads, but only at the bottom of the range.
            // Measured: at 1 kHz the reading is Q-invariant (16.99 dB at Q =
            // 20/10/5/2 alike, so the instrument is neutral there), while at
            // 150 Hz it moves 11.00 -> 13.09 -> 14.02 -> 14.52 dB over the same
            // sweep. That spread is the instrument, not the killer.
            // A fixed 100 Hz bandwidth gives every probe the same ~3.2 ms
            // settling time. The resulting reading is stable against the
            // remaining free parameter (150 Hz reads 14.36 / 14.60 / 14.71 dB
            // at BW = 50 / 100 / 200 Hz) and unchanged at 1k/3k/7k. This
            // in-band reading is what actually PROVES suppression -- it is a
            // measurement of the waveform, on vs off, and is the only such
            // proof in this section. `notchDepthDb()` (printed below) is only
            // the module reporting its own internal target state: it shows the
            // notch was AIMED and to what depth it was CONFIGURED, not that
            // the signal was attenuated by that amount. It recovers ground
            // truth on a killer clamped to maxDepthDb = -3 (reads 2.71..3.00
            // dB) only because the measurement filter -- not notchDepthDb --
            // was pointed at the real output. The 12 dB floor and the 500 ms
            // window are FR-16 and are untouched.
            nxstrip::BiquadMulti meas;
            meas.setBandpass(f0, f0 / 100.f, fs);

            const int   blocks   = (int)(0.5f * fs) / 16;   // 500 ms
            const int   tailFrom = blocks - (int)(0.05f * fs) / 16;
            uint32_t    rng = 9876u;
            double      onE = 0.0, offE = 0.0;
            int         onN = 0,  offN = 0;

            // Run A: killer engaged. Run B: identical input, no killer.
            for (int pass = 0; pass < 2; ++pass) {
                meas.reset();
                rng = 9876u;
                int n = 0;
                for (int b = 0; b < blocks; ++b) {
                    float buf[16];
                    for (int i = 0; i < 16; ++i, ++n) {
                        // The howl rises from nothing over ~200 ms, then holds.
                        const float t   = (float)n / fs;
                        const float env = t < 0.2f ? (t / 0.2f) : 1.f;
                        rng = rng * 1664525u + 1013904223u;
                        const float noise = 0.02f * ((float)(rng >> 8) * (1.f / 8388608.f) - 1.f);
                        buf[i] = noise + 0.5f * env * std::sin(6.283185307f * f0 * t);
                    }
                    if (pass == 0) k.process(buf, 16);
                    if (b >= tailFrom)
                        for (int i = 0; i < 16; ++i) {
                            const float y = meas.process(buf[i]);
                            if (pass == 0) { onE  += (double)y * y; ++onN;  }
                            else           { offE += (double)y * y; ++offN; }
                        }
                    else
                        for (int i = 0; i < 16; ++i) (void)meas.process(buf[i]);
                }
            }

            const double onRms  = std::sqrt(onE  / (onN  ? onN  : 1));
            const double offRms = std::sqrt(offE / (offN ? offN : 1));
            const double supp   = 20.0 * std::log10((offRms > 1e-12 ? offRms : 1e-12) /
                                                    (onRms  > 1e-12 ? onRms  : 1e-12));

            // Selectivity: `k` still holds the notch settled by the pass
            // above (autoRelease is off by default, and pass 1 never touched
            // k). Feed it noise-only content -- no tone, so nothing for the
            // analysis bank to confirm as a second source -- and compare
            // against the identical, unprocessed noise, both read through a
            // matched pair of the same constant-100 Hz-bandwidth band-pass,
            // centred one octave from the notch.
            //
            // The notch biquad itself is high-Q (bwOct ~ 0.036, i.e. Q ~ 40)
            // and was just driven hard at f0 for 500 ms; it takes real time
            // to ring down once the tone stops, and while it does its own
            // decaying output at ~f0 is a transient "tone" that a LOW-Q oob
            // filter (Q = fob/100 is only ~3 for the 150 -> 300 Hz probe)
            // does not reject well one octave away -- measured +6.94 dB
            // before adding the settle guard below, vs <0.1 dB at the other
            // three probes where the oob filter's Q is high enough to reject
            // it outright. So skip a settle period before measuring, long
            // enough for even the 150 Hz notch's ringdown (tau ~ Q/(pi f0)
            // ~ 85 ms) to decay by several time constants.
            nxstrip::BiquadMulti measOobOn, measOobOff;
            measOobOn.setBandpass(fob, fob / 100.f, fs);
            measOobOff.setBandpass(fob, fob / 100.f, fs);
            uint32_t rngSel = 0xC0FFEEu;
            double   onOobE = 0.0, offOobE = 0.0;
            int      onOobN = 0,  offOobN = 0;
            const int selBlocks    = (int)(0.6f * fs) / 16;   // 600 ms total
            const int selTailFrom  = selBlocks - (int)(0.2f * fs) / 16;  // measure the last 200 ms
            for (int b = 0; b < selBlocks; ++b) {
                float bufOn[16], bufOff[16];
                for (int i = 0; i < 16; ++i) {
                    rngSel = rngSel * 1664525u + 1013904223u;
                    const float s = 0.2f * ((float)(rngSel >> 8) * (1.f / 8388608.f) - 1.f);
                    bufOn[i] = s; bufOff[i] = s;
                }
                k.process(bufOn, 16);   // through the settled, still-engaged killer
                if (b < selTailFrom) {
                    for (int i = 0; i < 16; ++i) {
                        (void)measOobOn.process(bufOn[i]);
                        (void)measOobOff.process(bufOff[i]);
                    }
                    continue;
                }
                for (int i = 0; i < 16; ++i) {
                    const float yOn  = measOobOn.process(bufOn[i]);
                    const float yOff = measOobOff.process(bufOff[i]);
                    onOobE  += (double)yOn  * yOn;  ++onOobN;
                    offOobE += (double)yOff * yOff; ++offOobN;
                }
            }
            const double onOobRms  = std::sqrt(onOobE  / (onOobN  ? onOobN  : 1));
            const double offOobRms = std::sqrt(offOobE / (offOobN ? offOobN : 1));
            const double oobDelta  = 20.0 * std::log10((onOobRms  > 1e-12 ? onOobRms  : 1e-12) /
                                                        (offOobRms > 1e-12 ? offOobRms : 1e-12));

            std::printf("  %.0f Hz: notch %u @ %.2f Hz (%+.2f Hz err), depth %.2f dB (aim/config only, see comment)\n",
                        (double)f0, k.activeCount(), k.notchFreq(0),
                        k.notchFreq(0) - f0, k.notchDepthDb(0));
            std::printf("  %.0f Hz: out-of-band probe @ %.0f Hz (independent noise), on/off delta %+.2f dB\n",
                        (double)f0, (double)fob, oobDelta);
            char msg[160];
            std::snprintf(msg, sizeof msg,
                          "%.0f Hz: suppressed %.2f dB within 500 ms (need >= 12.0)",
                          (double)f0, supp);
            check(supp >= 12.0, msg);
            char actMsg[96];
            std::snprintf(actMsg, sizeof actMsg,
                          "%.0f Hz: exactly one notch is active", (double)f0);
            check(k.activeCount() == 1, actMsg);
            char selMsg[160];
            std::snprintf(selMsg, sizeof selMsg,
                          "%.0f Hz: programme material one octave away (%.0f Hz) is undisturbed "
                          "(%+.2f dB, need < 1.0 dB)", (double)f0, (double)fob, oobDelta);
            check(std::fabs(oobDelta) < 1.0, selMsg);
        }
    }

    std::printf("\n=== STEREO (inputs A/B): detect on the mono sum, notch BOTH L and R ===\n");
    {
        // A/B are stereo. The killer detects on 0.5*(L+R) and applies each notch to both channels via
        // BiquadMulti's pair path. Prove: feedback on L ONLY is (a) still detected (it survives in the
        // sum) and (b) notched on R as well as L -- the whole point of the stereo path.
        nx::LarsenKiller k; k.setSampleRate(fs);
        const float f[1] = { 1000.f };
        double dL, dR;
        driveStereo(k, f, 1, /*ampL*/0.4f, /*ampR*/0.0f, 1.5f, fs, &dL, &dR);   // feedback on L only
        check(k.activeCount() == 1, "L-only feedback allocates a notch (detected on the mono sum)");
        check(std::fabs(k.notchFreq(0) - 1000.f) < 12.f, "the notch sits on the fed frequency");

        // Now probe BOTH channels at the notch frequency; both must be suppressed >= 12 dB.
        double outL, outR;
        driveStereo(k, f, 1, 0.4f, 0.4f, 0.5f, fs, &outL, &outR);
        const double inRms = 0.4 * 0.70710678;                                  // sine RMS
        const double suppL = 20.0 * std::log10(inRms / (outL > 1e-9 ? outL : 1e-9));
        const double suppR = 20.0 * std::log10(inRms / (outR > 1e-9 ? outR : 1e-9));
        std::printf("  notch @ %.1f Hz: suppression L=%.1f dB  R=%.1f dB (need >= 12 both)\n",
                    k.notchFreq(0), suppL, suppR);
        check(suppL >= 12.0, "L is suppressed >= 12 dB");
        check(suppR >= 12.0, "R is suppressed >= 12 dB -- the notch reached the RIGHT channel too");

        // Symmetry: R-only feedback also allocates (the sum is symmetric in L/R).
        nx::LarsenKiller k2; k2.setSampleRate(fs);
        driveStereo(k2, f, 1, 0.0f, 0.4f, 1.5f, fs, &dL, &dR);
        check(k2.activeCount() == 1, "R-only feedback also allocates (sum is symmetric)");
    }

    std::printf(failures ? "\n%d FAILURE(S)\n" : "\nALL PASS\n", failures);
    return failures ? 1 : 0;
}
