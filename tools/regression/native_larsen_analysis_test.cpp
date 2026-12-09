// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// Host proofs for the Larsen ANALYSIS layer (measurement only — no notches,
// no policy). Story 2.2 / FR-16.
// Spec: docs/superpowers/specs/2026-07-22-larsen-feedback-killer-design.md
#include "../../native-preamp/dsp/BiquadMulti.hpp"
#include "../../native-preamp/dsp/LarsenAnalysis.hpp"
#include <cmath>
#include <cstdio>

static int failures = 0;
static void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok:  " : "FAIL:", what);
    if (!ok) ++failures;
}

// RMS of a sine at `f` pushed through `bq`, after letting the state settle.
static double bandpassRms(nxstrip::BiquadMulti& bq, float f, float fs) {
    bq.reset();
    const int warm = (int)(fs * 0.2f), meas = (int)(fs * 0.2f);
    double acc = 0.0;
    for (int n = 0; n < warm + meas; ++n) {
        const float x = std::sin(6.283185307f * f * (float)n / fs);
        const float y = bq.process(x);
        if (n >= warm) acc += (double)y * y;
    }
    return std::sqrt(acc / meas);
}

// RMS of the response to a constant DC input of 1.0, measured over the tail
// after the filter's transient has settled. A true band-pass (zero at DC)
// must drive this to ~0 regardless of how long the input has been applied.
static double dcResponse(nxstrip::BiquadMulti& bq, float fs) {
    bq.reset();
    const int warm = (int)(fs * 0.2f), meas = (int)(fs * 0.2f);
    double acc = 0.0;
    for (int n = 0; n < warm + meas; ++n) {
        const float y = bq.process(1.f);
        if (n >= warm) acc += (double)y * y;
    }
    return std::sqrt(acc / meas);
}

int main() {
    const float fs = 48000.f;

    std::printf("=== BiquadMulti::setBandpass ===\n");
    nxstrip::BiquadMulti bq;
    bq.setBandpass(1000.f, 5.764f, fs);

    const double atCentre = bandpassRms(bq, 1000.f, fs);
    const double sineRms  = 1.0 / std::sqrt(2.0);
    check(std::fabs(atCentre - sineRms) < 0.02,
          "unity (0 dB) gain at the centre frequency");

    const double oneOct = bandpassRms(bq, 2000.f, fs);
    const double aboveDb = 20.0 * std::log10(oneOct / atCentre);
    std::printf("measured: %.2f dB one octave above centre\n", aboveDb);
    check(aboveDb < -17.0, "well down one octave above centre (measured margin, ~1.8 dB margin)");

    const double lowOct = bandpassRms(bq, 500.f, fs);
    const double belowDb = 20.0 * std::log10(lowOct / atCentre);
    std::printf("measured: %.2f dB one octave below centre\n", belowDb);
    check(belowDb < -17.0, "well down one octave below centre (measured margin, ~1.8 dB margin)");

    // DC rejection: feed a true DC input (not a silent sin(0)) and confirm the
    // settled output is ~0. A true band-pass has a zero at DC, so this must be
    // essentially exact; the tolerance only accounts for the float settling tail.
    const double dc = dcResponse(bq, fs);
    check(dc < 1e-4, "no DC leakage (b1 == 0, zero at DC): constant-1.0 input settles to ~0");

    std::printf("\n=== analysis band bank ===\n");
    {
        nx::larsen::Analysis an;
        an.setSampleRate(fs);

        check(nx::larsen::kNumBands == 24, "24 bands");
        check(std::fabs(nx::larsen::bandCentreHz(0) - 150.f) < 0.5f,
              "lowest band centre is 150 Hz");
        check(std::fabs(nx::larsen::bandCentreHz(23) - 8072.f) < 5.f,
              "highest band centre is 8072 Hz");

        // bandCentreHz() is a constexpr TABLE, not a std::pow call, because it
        // is reached from the audio thread (FreqEstimator::start()). Verify the
        // table is the same function it replaced, to well under a cent.
        bool tableExact = true;
        for (int i = 0; i < nx::larsen::kNumBands; ++i) {
            const float want = 150.f * std::pow(2.f, (float)i * 0.25f);
            if (std::fabs(nx::larsen::bandCentreHz(i) - want) > want * 1e-6f)
                tableExact = false;
        }
        check(tableExact, "the band-centre table equals 150 * 2^(i/4) to 1e-6 relative");

        // Drive a 1 kHz sine for 400 ms in 16-frame blocks.
        float buf[16];
        int n = 0;
        for (int b = 0; b < (int)(fs * 0.4f) / 16; ++b) {
            for (int i = 0; i < 16; ++i, ++n)
                buf[i] = std::sin(6.283185307f * 1000.f * (float)n / fs);
            an.analyse(buf, 16);
        }

        // The band whose centre is closest to 1 kHz must dominate.
        int argmax = 0;
        for (int i = 1; i < nx::larsen::kNumBands; ++i)
            if (an.fastEnv(i) > an.fastEnv(argmax)) argmax = i;
        const float fc = nx::larsen::bandCentreHz(argmax);
        check(fc > 900.f && fc < 1150.f,
              "a 1 kHz sine peaks the band nearest 1 kHz");

        // Neighbours two bands away must be well down.
        const float peak = an.fastEnv(argmax);
        const float far  = an.fastEnv(argmax >= 2 ? argmax - 2 : argmax + 2);
        check(far < peak * 0.35f, "energy is localised, not smeared across the bank");

        // reset() must zero the whole bank. This used to check a fast AND a
        // slow follower per band; the slow bank was removed (it was ticked
        // every block and read by nothing but this line — residue of the
        // growth accelerator, which story 2.2 does not implement). Reworked
        // rather than deleted, and STRENGTHENED: it now also proves the
        // band-pass state is cleared, by asserting the bank stays at zero
        // through a block of digital silence right after the reset. A
        // non-reset band-pass would ring its stored energy into the envelope.
        an.reset();
        bool allZero = true;
        for (int i = 0; i < nx::larsen::kNumBands; ++i)
            if (an.fastEnv(i) != 0.f) allZero = false;
        check(allZero, "reset() zeroes every envelope");

        float silence[16] = {};
        an.analyse(silence, 16);
        bool stillZero = true;
        for (int i = 0; i < nx::larsen::kNumBands; ++i)
            if (an.fastEnv(i) != 0.f) stillZero = false;
        check(stillZero, "reset() also clears the band-pass state (silence after reset stays 0)");
    }

    std::printf("\n=== emergence test ===\n");
    {
        // threshLin for 11 dB (the default sensitivity): 10^(11/20) = 3.548
        const float kThresh11 = 3.548f;

        // (a) A lone sine must emerge.
        nx::larsen::Analysis an;
        an.setSampleRate(fs);
        float buf[16];
        int n = 0;
        for (int b = 0; b < (int)(fs * 0.5f) / 16; ++b) {
            for (int i = 0; i < 16; ++i, ++n)
                buf[i] = 0.3f * std::sin(6.283185307f * 1000.f * (float)n / fs);
            an.analyse(buf, 16);
        }
        const int em = an.emergentBand(kThresh11);
        check(em >= 0, "a lone sine produces an emergent band");
        if (em >= 0) {
            const float fc = nx::larsen::bandCentreHz(em);
            check(fc > 900.f && fc < 1150.f, "the emergent band is the right one");
        }

        // (b) Broadband noise must NOT emerge — this is the false-positive gate.
        nx::larsen::Analysis an2;
        an2.setSampleRate(fs);
        uint32_t rng = 22222u;
        for (int b = 0; b < (int)(fs * 0.5f) / 16; ++b) {
            for (int i = 0; i < 16; ++i) {
                rng = rng * 1664525u + 1013904223u;
                buf[i] = 0.3f * ((float)(rng >> 8) * (1.f / 8388608.f) - 1.f);
            }
            an2.analyse(buf, 16);
        }
        check(an2.emergentBand(kThresh11) < 0,
              "broadband noise produces NO emergent band");

        // (c) A harmonic stack (voice-like) must NOT emerge: energy is spread
        // over a series, so no single band stands out from its neighbourhood.
        nx::larsen::Analysis an3;
        an3.setSampleRate(fs);
        n = 0;
        for (int b = 0; b < (int)(fs * 0.5f) / 16; ++b) {
            for (int i = 0; i < 16; ++i, ++n) {
                const float t = (float)n / fs;
                float s = 0.f;
                for (int h = 1; h <= 8; ++h)
                    s += (0.4f / (float)h) * std::sin(6.283185307f * 200.f * (float)h * t);
                buf[i] = s;
            }
            an3.analyse(buf, 16);
        }
        check(an3.emergentBand(kThresh11) < 0,
              "a harmonic stack produces NO emergent band");
    }

    // Edge bands 0-2 and 21-23 have two of their four +-3/+-4 offsets fall
    // outside [0, kNumBands), so their neighbourhood mean is over cnt==2
    // instead of cnt==4 -- a thinner, one-sided, statistically more volatile
    // average. Verify the emergence test still works correctly there, and
    // measure how the margin compares to the interior (16.58 / 17.33 /
    // 17.15 dB at bands 3 / 12 / 20, per the design measurement).
    std::printf("\n=== emergence test: edge bands ===\n");
    {
        // threshLin for 11 dB (the default sensitivity): 10^(11/20) = 3.548
        const float kThresh11 = 3.548f;

        // Replicates emergentBand()'s neighbourhood computation via the
        // public accessors, so we can report the actual measured ratio
        // (not just whether it cleared threshold).
        auto neighbourhoodRatio = [](const nx::larsen::Analysis& an, int band) -> float {
            static const int kOffsets[4] = { -4, -3, 3, 4 };
            float sum = 0.f;
            int   cnt = 0;
            for (int oi = 0; oi < 4; ++oi) {
                const int j = band + kOffsets[oi];
                if (j < 0 || j >= nx::larsen::kNumBands || !an.bandActive(j)) continue;
                sum += an.fastEnv(j);
                ++cnt;
            }
            if (cnt == 0) return 0.f;
            const float mean = sum / (float)cnt;
            if (mean < 1e-6f) return 0.f;
            return an.fastEnv(band) / mean;
        };

        const int kEdgeBands[4] = { 0, 1, 22, 23 };

        // (d) Lone sine at each edge band must emerge, and must be reported
        // as the correct band -- not just "not crash".
        for (int idx = 0; idx < 4; ++idx) {
            const int band = kEdgeBands[idx];
            const float f = nx::larsen::bandCentreHz(band);

            nx::larsen::Analysis an;
            an.setSampleRate(fs);
            float buf[16];
            int n = 0;
            for (int b = 0; b < (int)(fs * 0.5f) / 16; ++b) {
                for (int i = 0; i < 16; ++i, ++n)
                    buf[i] = 0.3f * std::sin(6.283185307f * f * (float)n / fs);
                an.analyse(buf, 16);
            }

            const int em = an.emergentBand(kThresh11);
            char msg[96];
            std::snprintf(msg, sizeof(msg),
                           "lone sine at edge band %d (%.1f Hz) emerges as band %d", band, f, band);
            check(em == band, msg);

            const float ratio = neighbourhoodRatio(an, band);
            const float marginDb = 20.f * std::log10(ratio);
            std::printf("measured: edge band %d (%.1f Hz) emergence = %.2f dB"
                        " (threshold 11 dB, margin %.2f dB)\n",
                        band, f, marginDb, marginDb - 11.f);
        }

        // (e) Broadband noise must not produce a false emergence at the
        // edges specifically -- the concern this test exists to cover.
        nx::larsen::Analysis anNoise;
        anNoise.setSampleRate(fs);
        uint32_t rng = 33333u;
        float buf[16];
        for (int b = 0; b < (int)(fs * 0.5f) / 16; ++b) {
            for (int i = 0; i < 16; ++i) {
                rng = rng * 1664525u + 1013904223u;
                buf[i] = 0.3f * ((float)(rng >> 8) * (1.f / 8388608.f) - 1.f);
            }
            anNoise.analyse(buf, 16);
        }
        check(anNoise.emergentBand(kThresh11) < 0,
              "broadband noise produces NO emergent band (re-verified whole-bank result)");
        for (int idx = 0; idx < 4; ++idx) {
            const int band = kEdgeBands[idx];
            const float ratio = neighbourhoodRatio(anNoise, band);
            const float marginDb = ratio > 0.f ? 20.f * std::log10(ratio) : -999.f;
            std::printf("measured: edge band %d under broadband noise = %.2f dB"
                        " (threshold 11 dB)\n", band, marginDb);
            char msg[96];
            std::snprintf(msg, sizeof(msg),
                           "edge band %d stays below threshold under broadband noise", band);
            check(ratio < kThresh11, msg);
        }
    }

    std::printf("\n=== zero-crossing frequency estimator ===\n");
    {
        const float probes[] = { 150.f, 1000.f, 3000.f, 7000.f };
        for (float f0 : probes) {
            nx::larsen::FreqEstimator fe;
            fe.setSampleRate(fs);
            fe.start(f0);                     // seeded at the band centre
            float buf[16];
            int n = 0;
            for (int b = 0; b < (int)(fs * 0.25f) / 16 && !fe.ready(); ++b) {
                for (int i = 0; i < 16; ++i, ++n)
                    buf[i] = 0.5f * std::sin(6.283185307f * f0 * (float)n / fs);
                fe.feed(buf, 16);
            }
            char msg[128];
            std::snprintf(msg, sizeof msg,
                          "estimator converges at %.0f Hz (got %.2f Hz)",
                          (double)f0, (double)fe.frequencyHz());
            check(fe.ready() && std::fabs(fe.frequencyHz() - f0) < f0 * 0.005f, msg);
        }

        // Seeded at the band centre but the real tone is off-centre: the
        // estimator must report the TONE, not the seed. This is the whole
        // point — the band says roughly where, the estimator says exactly.
        nx::larsen::FreqEstimator fe;
        fe.setSampleRate(fs);
        fe.start(1000.f);
        float buf[16];
        int n = 0;
        for (int b = 0; b < (int)(fs * 0.25f) / 16 && !fe.ready(); ++b) {
            for (int i = 0; i < 16; ++i, ++n)
                buf[i] = 0.5f * std::sin(6.283185307f * 1063.f * (float)n / fs);
            fe.feed(buf, 16);
        }
        check(fe.ready() && std::fabs(fe.frequencyHz() - 1063.f) < 8.f,
              "reports the actual tone (1063 Hz), not the 1000 Hz seed");
    }

    std::printf(failures ? "\n%d FAILURE(S)\n" : "\nALL PASS\n", failures);
    return failures ? 1 : 0;
}
