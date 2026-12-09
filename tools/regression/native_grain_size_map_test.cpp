// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// native_grain_size_map_test.cpp — Graindr grain-size piecewise mapping.
//
// The grain-size knob is remapped so the musically important small grains
// (1–50 ms) occupy the first 20% of travel, and 50–1000 ms the remaining 80%.
// Two linear segments, continuous at the norm=0.2 breakpoint (= 50 ms).
//
// Compile & run (from repo root):
//   c++ -std=c++17 -I native-preamp tools/regression/native_grain_size_map_test.cpp -o /tmp/gs && /tmp/gs
#include "Params.h"
#include <cstdio>
#include <cmath>

using param_conv::toGrainSize;

int main() {
    int failures = 0;
    auto approx = [&](float got, float want, float tol, const char* what) {
        const bool ok = std::fabs(got - want) <= tol;
        std::printf("%s %s (got %.4f, want %.4f)\n", ok ? "ok:  " : "FAIL:", what, got, want);
        if (!ok) ++failures;
    };

    // Endpoints + breakpoint
    approx(toGrainSize(0.0f),  1.0f,    1e-3f, "norm 0.0 -> 1 ms");
    approx(toGrainSize(0.2f),  50.0f,   1e-2f, "norm 0.2 -> 50 ms (breakpoint)");
    approx(toGrainSize(1.0f),  1000.0f, 1e-2f, "norm 1.0 -> 1000 ms");

    // Default sits in the first segment: 25 ms at norm (25-1)/245.
    approx(toGrainSize(0.097959f), 25.0f, 0.05f, "norm 0.097959 -> ~25 ms (default)");

    // Segment slopes: 245 ms/unit below the breakpoint, 1187.5 above.
    approx(toGrainSize(0.1f), 1.0f + 0.1f * 245.0f,            1e-2f, "first segment slope 245");
    approx(toGrainSize(0.6f), 50.0f + (0.6f - 0.2f) * 1187.5f, 1e-1f, "second segment slope 1187.5");

    // Continuity: both formulas agree at the breakpoint.
    approx(toGrainSize(0.2f), toGrainSize(0.20001f), 0.05f, "continuous at breakpoint");

    std::printf(failures ? "\n%d FAILURE(S)\n" : "\nALL PASS\n", failures);
    return failures ? 1 : 0;
}
