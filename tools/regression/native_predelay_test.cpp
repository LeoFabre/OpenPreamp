// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// Standalone unit test for nxdsp::MonoPredelay.
// Build: clang++ -std=c++17 -O2 -I native-preamp/dsp \
//        tools/regression/native_predelay_test.cpp -o /tmp/predelay_test && /tmp/predelay_test
#include "MonoPredelay.hpp"
#include <cassert>
#include <cstdio>
#include <cmath>

int main() {
    using nxdsp::MonoPredelay;

    // Test 1: delay 0 ms → pass-through (out == in, same sample).
    {
        MonoPredelay pd;
        pd.reset(48000.f, 500.f);
        pd.setDelayMs(0.f);
        assert(pd.processSample(1.0f) == 1.0f);
        assert(pd.processSample(-0.5f) == -0.5f);
        assert(pd.processSample(0.25f) == 0.25f);
    }

    // Test 2: settled 10 ms delay (480 smpls @ 48k) → impulse comes back ~480 samples later.
    {
        MonoPredelay pd;
        pd.reset(48000.f, 500.f);
        pd.setDelayMs(10.f);
        for (int i = 0; i < 48000; ++i) pd.processSample(0.f); // settle the slew (>> ramp)
        pd.processSample(1.0f); // impulse in
        int idx = -1;
        for (int i = 0; i < 2000; ++i) {
            if (pd.processSample(0.f) > 0.5f) { idx = i; break; }
        }
        // impulse written at write head, read at head-480 → reappears 479 ticks later.
        assert(idx >= 470 && idx <= 480);
    }

    // Test 3: delay clamps to max (asking 9999 ms on a 500 ms buffer must not crash / read OOB).
    {
        MonoPredelay pd;
        pd.reset(48000.f, 500.f);
        pd.setDelayMs(9999.f);
        for (int i = 0; i < 100000; ++i) {
            float y = pd.processSample(0.1f);
            assert(std::isfinite(y));
        }
    }

    printf("native_predelay_test: PASS\n");
    return 0;
}
