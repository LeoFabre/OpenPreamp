// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// Verifies the predelay default (0 ms) is transparent and a non-zero predelay
// delays the verb-send signal, exercised through the same call path InputCore uses.
// Build: clang++ -std=c++17 -O2 -I native-preamp/dsp \
//        tools/regression/native_predelay_integration_test.cpp -o /tmp/predelay_int && /tmp/predelay_int
#include "MonoPredelay.hpp"
#include <cassert>
#include <cstdio>

int main() {
    using nxdsp::MonoPredelay;
    // Default (0 ms) must be transparent — the reverb path at predelay=0 is unchanged.
    MonoPredelay pd;
    pd.reset(48000.f, 500.f);
    pd.setDelayMs(0.f);
    for (int i = 0; i < 256; ++i) {
        float x = (i == 3) ? 1.0f : 0.0f;
        assert(pd.processSample(x) == x);
    }
    // 5 ms predelay (240 smpls) delays a constant onset.
    MonoPredelay pd2;
    pd2.reset(48000.f, 500.f);
    pd2.setDelayMs(5.f);
    for (int i = 0; i < 48000; ++i) pd2.processSample(0.f); // settle
    float first = pd2.processSample(1.0f);
    assert(first == 0.0f); // not immediate — delayed
    printf("native_predelay_integration_test: PASS\n");
    return 0;
}
