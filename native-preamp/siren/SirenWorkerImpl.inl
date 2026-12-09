// SPDX-License-Identifier: PolyForm-Shield-1.0.0
// native-preamp/siren/SirenWorkerImpl.inl -- the thread that renders the siren on its own core.
//
// NOT a .cpp, on purpose: the Bela Makefile globs *.cpp and compiles them with clang, and on the A53 this
// solver is 8 % slower under clang, and its fast exp slower rather than faster (measured 2026-11-05). The
// deploy pipeline compiles this file with g++ into a .S, which the Makefile does assemble. Both compilers
// meet at the SirenLink interface; the engine header is instantiated in this translation unit ONLY, so the
// linker cannot pick clang's copy of it.
//
// A plain Linux SCHED_FIFO thread on an isolated core, not an EVL one: the audio thread never waits on
// it, it has no out-of-band deadline of its own, and the ring carries it through a late wake-up. Its
// only syscall on the hot path is the sleep when the ring is full.
#include "SirenLink.h"
#include "SirenConfig.h"
#include "../../third_party/dubplex-siren-core/dsp/DenormalGuard.hpp"
#include <cstdio>
#include <cstdlib>
#include <thread>
#include <time.h>
#if defined(__linux__)
#include <pthread.h>
#include <sched.h>
#endif

namespace nxsiren {
namespace {

// NOT the audio block, and that matters: the ring decouples them, and at 16 frames this solver leaves the
// reference. Mode 3, Tone 4, Speed OFF oscillates at 2060 Hz where the Siren-1 VST (256 frames) gives 430 Hz, at
// twice the cost, because the LFO steps once per block. At 64 frames it lands on 430 Hz, for no added latency.
constexpr int kBlock = 64;
std::thread       gThread;
std::atomic<bool> gRun{false};

void sleepUs(long us)
{
    timespec ts{ 0, us * 1000 };
    nanosleep(&ts, nullptr);
}

void placeThisThread()
{
#if defined(__linux__)
    // ENGINE_SIREN_CPU=off leaves it to the scheduler, for a machine without isolated cores.
    const char* env = std::getenv("ENGINE_SIREN_CPU");
    const int cpu = env ? std::atoi(env) : 2;
    if (env && (env[0] < '0' || env[0] > '9')) return;
    cpu_set_t set; CPU_ZERO(&set); CPU_SET(cpu, &set);
    if (pthread_setaffinity_np(pthread_self(), sizeof set, &set) != 0)
        std::fprintf(stderr, "siren worker: cannot pin to core %d\n", cpu);
    sched_param sp{}; sp.sched_priority = 80;
    if (pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp) != 0)
        std::fprintf(stderr, "siren worker: cannot get SCHED_FIFO\n");
#endif
}

void loop(SirenLink* link, double fs)
{
    placeThisThread();
    ftz::armOnce();
    static siren::SirenEngine engine;     // static: it never touches a stack page it did not warm
    engine = siren::SirenEngine();        // a restart must not inherit the last run's charge
    siren::SirenEngine::Params p;
    p.oversample = kOversample;
    engine.setParameters(p);
    engine.prepare(fs, kBlock);
    float block[kBlock];
    float* channels[1] = { block };
    uint64_t last = ~0ull;
    while (gRun.load(std::memory_order_relaxed))
    {
        if (link->freeFrames() < (uint32_t) kBlock) { sleepUs(100); continue; }
        const SirenControl c = link->control();
        const uint64_t packed = SirenLink::pack(c);
        if (packed != last)
        {
            last = packed;
            p.trigBtn = c.trigBtn; p.sirenBtn = c.sirenBtn; p.toneBtn = c.toneBtn; p.power = c.power;
            p.tone = c.tone; p.mode = c.mode; p.speed = c.speed; p.volume = c.volume;
            // The slow-regime refinement costs 4.5-6.7 ms in one block in Mode 2, and more than the ring holds at
            // a Mode 4 cold start (137 ms late), for no pitch or level change there. A/B-listened against the VST.
            p.slowRefine = (c.mode == 1 || c.mode == 3) ? 0 : -1;
            engine.setParameters(p);
        }
        for (float& x : block) x = 0.f;
        engine.process(channels, 1, kBlock);
        link->write(block, kBlock);
        link->setLed(engine.ledLevel());
    }
}

} // namespace

bool startWorker(SirenLink& link, double sampleRate)
{
    if (gRun.exchange(true)) return false;
    gThread = std::thread(loop, &link, sampleRate);
    return true;
}

void stopWorker()
{
    if (!gRun.exchange(false)) return;
    if (gThread.joinable()) gThread.join();
}

} // namespace nxsiren
