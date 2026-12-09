// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// The siren on its own core: the ring and the controls (siren/SirenLink.h), and the worker
// (siren/SirenWorkerImpl.inl). Same engine, other thread: the samples must be the same ones.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <thread>
#include <vector>
#include "../../native-preamp/siren/SirenWorkerImpl.inl"

using namespace nxsiren;
static int failures = 0;
static void check(const char* m, bool ok) { std::printf("  [%s] %s\n", ok ? "PASS" : "FAIL", m); if (!ok) ++failures; }

int main()
{
    std::printf("=== controls survive the 64-bit word ===\n");
    {
        bool ok = true;
        for (int t = 0; t < 4; ++t) for (int m = 0; m < 4; ++m) for (int s = 0; s < 4; ++s) for (int b = 0; b < 16; ++b)
        {
            SirenControl c; c.tone = t; c.mode = m; c.speed = s; c.trigBtn = b & 1; c.sirenBtn = b & 2; c.toneBtn = b & 4;
            c.power = b & 8; c.volume = 0.123f * (float) t;
            const SirenControl d = SirenLink::unpack(SirenLink::pack(c));
            ok = ok && d.tone == t && d.mode == m && d.speed == s && d.trigBtn == c.trigBtn && d.sirenBtn == c.sirenBtn
                 && d.toneBtn == c.toneBtn && d.power == c.power && d.volume == c.volume;
        }
        check("every combination round-trips", ok);
        check("a word is lock-free, so the audio thread cannot block on it", std::atomic<uint64_t>::is_always_lock_free);
    }
    std::printf("=== ring ===\n");
    {
        static SirenLink l; float in[16], out[16];
        check("empty: the whole capacity is free", l.freeFrames() == SirenLink::kCapacity);
        std::fill(out, out + 16, 1.f); l.read(out, 16);
        check("empty read: zeros", std::all_of(out, out + 16, [](float x) { return x == 0.f; }));
        check("empty read: counted as an underrun", l.underruns() == 1);
        // Across the wrap, several times round: nothing lost, nothing reordered.
        bool order = true; float next = 1.f, expect = 1.f;
        for (int i = 0; i < 100; ++i)
        {
            for (float& x : in) x = next++;
            l.write(in, 16); l.read(out, 16);
            for (float x : out) { if (x != expect) order = false; expect += 1.f; }
        }
        check("100 blocks across the wrap: same samples, same order", order);
        check("no underrun while fed", l.underruns() == 1);
        for (int i = 0; i < (int) SirenLink::kCapacity / 16; ++i) { for (float& x : in) x = 7.f; l.write(in, 16); }
        check("kCapacity frames fill it", l.freeFrames() == 0);
        float part[40]; l.read(part, 40);
        check("a partial block frees exactly what was read", l.freeFrames() == 40);
    }
    std::printf("=== worker against the engine rendered directly ===\n");
    {
        const int N = 64, seconds = 3, total = 44100 * seconds / N * N;
        SirenControl c; c.power = true; c.tone = 2; c.mode = 3; c.speed = 2; c.volume = 0.5f;
        // Direct: what InputCore does inline.
        static siren::SirenEngine e; siren::SirenEngine::Params p; p.oversample = kOversample;
        e.setParameters(p); e.prepare(44100.0, N);
        p.power = c.power; p.tone = c.tone; p.mode = c.mode; p.speed = c.speed; p.volume = c.volume;
        p.slowRefine = 0;   // the worker cuts it in Modes 2 and 4, this test runs Mode 4
        e.setParameters(p);
        std::vector<float> direct(total); float* ch[1];
        for (int i = 0; i < total; i += N) { ch[0] = &direct[i]; e.process(ch, 1, N); }
        // Worker: the audio thread is simulated, reading 16 frames only when they are there.
        static SirenLink l; l.setControl(c);
        check("worker starts", startWorker(l, 44100.0));
        check("it cannot be started twice", !startWorker(l, 44100.0));
        std::vector<float> got(total); int have = 0; const auto t0 = std::chrono::steady_clock::now();
        while (have < total && std::chrono::steady_clock::now() - t0 < std::chrono::seconds(60))
        {
            if (SirenLink::kCapacity - l.freeFrames() >= (uint32_t) N) { l.read(&got[have], N); have += N; }
            else std::this_thread::yield();
        }
        const float led = l.led();
        stopWorker(); stopWorker();
        check("it delivers", have == total);
        int diff = 0; for (int i = 0; i < have; ++i) if (got[i] != direct[i]) ++diff;
        std::printf("  [dbg] %d samples differ out of %d\n", diff, have);
        check("the worker's samples are the engine's samples, bit for bit", diff == 0);
        check("the LED follows the rail", led > 0.5f);
        // Pressing a button while it runs: the control word reaches the engine.
        static SirenLink l2; SirenControl off; off.power = false; l2.setControl(off);
        startWorker(l2, 44100.0);
        auto drain = [&](double secs) { float b[16]; double peak = 0; const auto t = std::chrono::steady_clock::now();
            int got16 = 0; const int want = (int) (secs * 44100 / 16);
            while (got16 < want && std::chrono::steady_clock::now() - t < std::chrono::seconds(30))
                if (SirenLink::kCapacity - l2.freeFrames() >= 16u) { l2.read(b, 16); ++got16; for (float x : b) peak = std::max(peak, (double) std::fabs(x)); } else std::this_thread::yield();
            return peak; };
        const double silent = drain(0.2);
        SirenControl on = c; l2.setControl(on);
        const double loud = drain(0.5);
        stopWorker();
        std::printf("  [dbg] off %.6f on %.3f\n", silent, loud);
        check("powered off: exact zero", silent == 0.0);
        check("a control written while it runs reaches the engine", loud > 0.05);
    }
    if (failures) { std::printf("=== FAILURES (%d) ===\n", failures); return 1; }
    std::printf("=== ALL PASS ===\n");
    return 0;
}
