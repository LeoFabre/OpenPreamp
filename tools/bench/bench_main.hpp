// SPDX-License-Identifier: PolyForm-Shield-1.0.0
#pragma once
// Generic perf driver. A harness_<plugin>.hpp must be included BEFORE this.
//   usage: <bin> <presetName>
// Renders the full deterministic signal repeatedly through one engine instance,
// times the render loop with CLOCK_MONOTONIC, prints median ns/sample + xRT.
#include "test_signal.hpp"
#include "bench_common.hpp"
#include <string>
#include <vector>
#include <cstdio>
#include <algorithm>

int main(int argc, char** argv) {
    if (argc < 2) { std::fprintf(stderr, "usage: %s <preset>\n", argv[0]); return 2; }
    const std::string preset = argv[1];

    std::vector<float> inL, inR;
    testsig::makeStereo(inL, inR);
    std::vector<float> outL(testsig::kTotal), outR(testsig::kTotal);

    harness::Engine eng;
    harness::prepare(eng);
    if (!harness::applyPreset(eng, preset)) { std::fprintf(stderr, "unknown preset\n"); return 2; }

    auto once = [&]() {
        for (int off = 0; off < testsig::kTotal; off += testsig::kBlock) {
            const int n = std::min(testsig::kBlock, testsig::kTotal - off);
            harness::render(eng, &inL[off], &inR[off], &outL[off], &outR[off], n);
        }
    };

    once();  // warm up
    const int reps = 20;
    std::vector<double> samples; samples.reserve(reps);
    for (int r = 0; r < reps; ++r) {
        const double t0 = bench::now();
        once();
        samples.push_back(bench::now() - t0);
    }
    const double med_ns      = bench::median(samples);
    const double perSample   = med_ns / double(testsig::kTotal);
    const double audioSec     = double(testsig::kTotal) / testsig::kFs;
    const double xrt          = audioSec / (med_ns * 1e-9);
    std::printf("%-14s ns/sample=%7.2f  xRT=%8.1f\n", preset.c_str(), perSample, xrt);
    return 0;
}
