// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// native_surface_queue_test.cpp -- the surface thread's own SPSC into InputCore. drainParams() must
// apply both queues, the control queue first, and readers must see the result through paramNorm().
//
// Compile & run (from repo root):
//   c++ -std=c++17 -I native-preamp -I native-preamp/dsp/freeverb -I native-preamp/dsp/sampletower \
//       native-preamp/dsp/freeverb/revmodel.cpp native-preamp/dsp/freeverb/comb.cpp \
//       native-preamp/dsp/freeverb/allpass.cpp native-preamp/dsp/sampletower/AudioFile.cpp \
//       tools/regression/native_surface_queue_test.cpp -pthread -o /tmp/sq && /tmp/sq

#include "InputCore.h"
#include "Params.h"
#include <cstdio>
#include <memory>
#include <thread>

static int gFail = 0, gChecks = 0;
#define CHECK(c) do { ++gChecks; if (!(c)) { ++gFail; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

int main() {
    auto core = std::make_unique<InputCore>();
    core->setSampleRate(44100.f);
    core->applyDefaults();

    // Each queue reaches setParam.
    CHECK(core->pushParamSurface(ParamMsg{(uint16_t)ParamId::MASTER_GAIN, 0.25f}));
    CHECK(core->pushParam(ParamMsg{(uint16_t)ParamId::BOOTH_GAIN, 0.75f}));
    core->drainParams();
    CHECK(core->paramNorm(ParamId::MASTER_GAIN) == 0.25f);
    CHECK(core->paramNorm(ParamId::BOOTH_GAIN) == 0.75f);

    // Same id on both in one drain: the surface queue drains second.
    CHECK(core->pushParam(ParamMsg{(uint16_t)ParamId::STRIP_A_GAIN, 0.1f}));
    CHECK(core->pushParamSurface(ParamMsg{(uint16_t)ParamId::STRIP_A_GAIN, 0.2f}));
    core->drainParams();
    CHECK(core->paramNorm(ParamId::STRIP_A_GAIN) == 0.2f);

    // Full queue: refused, never overwrites, and drains back to usable.
    unsigned pushed = 0;
    while (core->pushParamSurface(ParamMsg{(uint16_t)ParamId::STRIP_B_GAIN, 0.5f})) ++pushed;
    CHECK(pushed == InputCore::kSurfaceQueueCap - 1);
    core->drainParams();
    CHECK(core->pushParamSurface(ParamMsg{(uint16_t)ParamId::STRIP_B_GAIN, 0.6f}));
    core->drainParams();
    CHECK(core->paramNorm(ParamId::STRIP_B_GAIN) == 0.6f);

    // The checks ControlServer does before pushParam hold here too.
    CHECK(!core->pushParamSurface(ParamMsg{(uint16_t)ParamId::_COUNT, 0.5f}));
    CHECK(!core->pushParamSurface(ParamMsg{(uint16_t)ParamId::STRIP_B_GAIN, std::nanf("")}));
    CHECK(!core->pushParamSurface(ParamMsg{(uint16_t)ParamId::STRIP_B_GAIN, HUGE_VALF}));
    CHECK(core->pushParamSurface(ParamMsg{(uint16_t)ParamId::STRIP_B_GAIN, 7.f}));
    core->drainParams();
    CHECK(core->paramNorm(ParamId::STRIP_B_GAIN) == 1.f);

    // Two real producers and one consumer, one queue each: everything arrives, last value wins.
    std::atomic<bool> go{true};
    std::thread consumer([&] { while (go.load()) core->drainParams(); });
    std::thread a([&] { for (int i = 0; i <= 200000; ++i) while (!core->pushParam(ParamMsg{(uint16_t)ParamId::STRIP_C_GAIN, i / 200000.f})) {} });
    std::thread b([&] { for (int i = 0; i <= 200000; ++i) while (!core->pushParamSurface(ParamMsg{(uint16_t)ParamId::STRIP_D_GAIN, i / 200000.f})) {} });
    a.join(); b.join(); go.store(false); consumer.join();
    core->drainParams();
    CHECK(core->paramNorm(ParamId::STRIP_C_GAIN) == 1.f);
    CHECK(core->paramNorm(ParamId::STRIP_D_GAIN) == 1.f);

    std::printf("native_surface_queue_test: %d checks, %d failed\n", gChecks, gFail);
    return gFail ? 1 : 0;
}
