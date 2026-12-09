// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// native_sampler_decode_status_test.cpp — SamplerControl decode-failure mask.
//
// The webapp must distinguish "slot has a configured path but the engine could
// NOT decode it" (e.g. file too large for the device's locked RAM, corrupt, or
// missing) from a genuinely empty slot. SamplerControl exposes this per-slot
// outcome as a bitmask via decodeFailedMask() (bit i set => slot i has a
// non-empty path that failed to decode).
//
// Compile & run (from repo root):
//   c++ -std=c++17 -I native-preamp/dsp/sampletower \
//       tools/regression/native_sampler_decode_status_test.cpp \
//       native-preamp/dsp/sampletower/AudioFile.cpp -o /tmp/sdstest && /tmp/sdstest
#include "SamplerControl.hpp"
#include "Sampler.hpp"
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
#include <vector>

using namespace st;

// Minimal valid 16-bit mono PCM WAV (8 kHz, 8 samples) — enough for dr_wav.
static void writeTinyWav(const std::string& path) {
    const uint32_t sr = 8000, nsamp = 8;
    const uint16_t ch = 1, bits = 16;
    const uint32_t dataBytes = nsamp * ch * (bits / 8);
    const uint32_t byteRate = sr * ch * (bits / 8);
    const uint16_t blockAlign = ch * (bits / 8);
    std::ofstream f(path, std::ios::binary);
    auto w32 = [&](uint32_t v) {
        f.put((char)(v & 0xFF)).put((char)((v >> 8) & 0xFF))
         .put((char)((v >> 16) & 0xFF)).put((char)((v >> 24) & 0xFF));
    };
    auto w16 = [&](uint16_t v) { f.put((char)(v & 0xFF)).put((char)((v >> 8) & 0xFF)); };
    f.write("RIFF", 4); w32(36 + dataBytes); f.write("WAVE", 4);
    f.write("fmt ", 4); w32(16); w16(1); w16(ch); w32(sr); w32(byteRate); w16(blockAlign); w16(bits);
    f.write("data", 4); w32(dataBytes);
    for (uint32_t i = 0; i < nsamp; ++i) w16((uint16_t)(int16_t)1000);
}

static void writeConfig(const std::string& path, const std::vector<std::string>& slots) {
    std::ofstream f(path, std::ios::binary);
    f << "{\n  \"samples\": [\n";
    for (size_t i = 0; i < slots.size(); ++i) {
        f << "    {\"path\": \"" << slots[i] << "\", \"loop\": false}"
          << (i + 1 < slots.size() ? ",\n" : "\n");
    }
    f << "  ]\n}\n";
}

int main() {
    const std::string tmp = "/tmp/nx_sdstest";
    std::system(("mkdir -p " + tmp).c_str());
    const std::string wav = tmp + "/ok.wav";
    const std::string cfg = tmp + "/cfg.json";
    const std::string missing = tmp + "/does_not_exist.wav";
    writeTinyWav(wav);

    Sampler s;
    s.setHostSampleRate(48000.0);
    SamplerControl ctl;

    // slot0 = valid, slot1 = bogus path, slot2 = empty.
    writeConfig(cfg, {wav, missing, ""});
    ctl.loadInitial(s, cfg);
    uint16_t m = ctl.decodeFailedMask();
    assert((m & (1u << 0)) == 0 && "slot0 valid -> no fail bit");
    assert((m & (1u << 1)) != 0 && "slot1 bogus -> fail bit set");
    assert((m & (1u << 2)) == 0 && "slot2 empty -> no fail bit");
    assert(s.voice(0).isLoaded() && "slot0 buffer applied");
    assert(!s.voice(1).isLoaded() && "slot1 never loaded");

    // Reload with the failures swapped: slot0 -> bogus, slot1 -> valid.
    writeConfig(cfg, {missing, wav, ""});
    ctl.reloadFromConfig(cfg);
    ctl.drain(s); // apply queued swaps
    m = ctl.decodeFailedMask();
    assert((m & (1u << 0)) != 0 && "slot0 now bogus -> fail bit set");
    assert((m & (1u << 1)) == 0 && "slot1 now valid -> fail bit cleared");
    assert(!s.voice(0).isLoaded() && "slot0 ejected (decode failed)");
    assert(s.voice(1).isLoaded() && "slot1 now loaded");

    std::printf("native_sampler_decode_status_test: OK\n");
    return 0;
}
