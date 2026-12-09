// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// native_sampler_voice_test.cpp — SampleVoice pointer-swap primitive.
// Compile & run (from repo root):
//   c++ -std=c++17 -I native-preamp/dsp/sampletower \
//       tools/regression/native_sampler_voice_test.cpp -o /tmp/svtest && /tmp/svtest
#include "SampleBuffer.hpp"
#include "SampleVoice.hpp"
#include <cstdio>
#include <cassert>
#include <vector>

using st::SampleBuffer;
using st::SampleVoice;

static SampleBuffer* makeConst(float value, size_t n) {
    std::vector<std::vector<float>> ch(2, std::vector<float>(n, value));
    return new SampleBuffer(std::move(ch), (double)n, 48000.0);
}

int main() {
    assert(SampleBuffer::live().load() == 0);

    SampleVoice v;
    v.setHostSampleRate(48000.0);

    // Empty voice: not loaded, render is silent.
    float L[16] = {0}, R[16] = {0};
    v.start(); v.render(L, R, 16);
    assert(!v.isLoaded());
    assert(L[0] == 0.f);

    // Load buffer A (constant 0.5), play one frame, expect ~0.5.
    SampleBuffer* a = makeConst(0.5f, 8);
    SampleBuffer* old = v.swapBuffer(a);
    assert(old == nullptr);
    assert(v.isLoaded());
    v.setLooping(true);
    v.start();
    for (int i = 0; i < 16; ++i) L[i] = R[i] = 0.f;
    v.render(L, R, 4);
    assert(L[0] > 0.49f && L[0] < 0.51f);

    // Swap to buffer B (constant -0.25): swapBuffer returns A, playback resets.
    SampleBuffer* b = makeConst(-0.25f, 8);
    SampleBuffer* ret = v.swapBuffer(b);
    assert(ret == a);
    assert(!v.isPlaying());          // swap resets playback
    delete ret;                      // caller frees the retired buffer
    v.start();
    for (int i = 0; i < 16; ++i) L[i] = R[i] = 0.f;
    v.render(L, R, 4);
    assert(L[0] < -0.24f && L[0] > -0.26f);

    // Swap to null = eject: silent, not loaded.
    SampleBuffer* ret2 = v.swapBuffer(nullptr);
    assert(ret2 == b);
    delete ret2;
    assert(!v.isLoaded());
    for (int i = 0; i < 16; ++i) L[i] = R[i] = 0.f;
    v.start(); v.render(L, R, 4);
    assert(L[0] == 0.f);

    assert(SampleBuffer::live().load() == 0); // no leaks
    std::printf("native_sampler_voice_test: OK\n");
    return 0;
}
