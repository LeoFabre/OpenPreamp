# Core isolation + RT multicore (EVL) — Design

**Date:** 2026-06-10
**Status:** Approved
**Goal:** Run the full nexus-preamp graph (6 tracks) at `-p 32` (0.73 ms/buffer @ 44.1 kHz) with zero underruns, production stack active. `-p 64` with headroom is the intermediate milestone.

## Context

- Device: Bela PocketBeagle2, 4× Cortex-A53, kernel `6.12.49-ti-arm64-r55-evl-2` (SMP EVL), libevl 0.55. No `isolcpus` today; cmdline lives in `/boot/firmware/extlinux/extlinux.conf`.
- Sushi runs as libsushi (reactive frontend) inside a Bela project (`bela-project/render.cpp`), which hardcodes `options.rt_cpu_cores = 1` (render.cpp:32) — the whole graph is serialised on one core.
- The optimised graph is clean at `-p 128` single-core; 64/32/16 underrun. A trivial 1-plugin graph is clean down to `-p 8`, so this is a single-core throughput limit, not a plugin-DSP limit.
- Sushi's engine already supports parallel track rendering: `AudioGraph` distributes tracks across a Twine `WorkerPool` (`rt_cpu_cores` → N workers, barrier per chunk via `wakeup_and_wait()`). Tracks can be pinned to a specific worker from the JSON config (`"thread": N` per track, handled by `json_configurator.cpp` → `add_to_thread()`).
- Current Sushi build has `TWINE_WITH_EVL=OFF`: workers would be plain inband pthreads, unusable from the EVL out-of-band audio context. Rebuild required.
- In production only the webapp backend coexists with audio (lightweight: serves the frontend + gRPC-over-websocket proxy). The Bela daemon (web IDE) is a dev tool, stopped in production.

## Target architecture

### Core partition

| Core | Role |
|---|---|
| 0 | System: kernel housekeeping, generic IRQs, backend, sshd |
| 1–3 | **Isolated** (`isolcpus=1-3 irqaffinity=0`): audio only |

- The Bela audio thread (EVL out-of-band, paced by the PRU) is pinned to an isolated core. During track rendering it sleeps in `wakeup_and_wait()`, so it can share a core with a worker without real contention.
- 3 Twine EVL workers (`rt_cpu_cores=3`), one per isolated core, render the 6 tracks in parallel.
- The backend is confined to core 0 (`taskset`/systemd `CPUAffinity` in `nexus-utils/start-backend.sh`).

### Staged delivery

Each stage is benched before moving to the next, so a regression is attributable to a single change.

**Stage 1 — Isolation only (no rebuild).**
Kernel cmdline change + pin backend to core 0 + pin the Bela audio thread to an isolated core. `rt_cpu_cores` stays 1. Bench 128/64/32: measures what isolation alone buys (inband noise, cache pollution, IRQs).

**Stage 2 — EVL multicore.**
Rebuild libsushi with `-DTWINE_WITH_EVL=ON` (init the `twine/` submodule first), rebuild the Bela binary with `rt_cpu_cores` read from `SUSHI_RT_CORES` env var (default 1) instead of hardcoded, explicit track placement via `"thread": N` in the JSON. Bench: target `-p 64` clean with headroom, then push `-p 32`.

**Stage 3 — Tuning (only if `-p 32` doesn't pass).**
`nohz_full=1-3 rcu_nocbs=1-3`, rebalance track placement from Sushi's per-track performance timers, fine-grained audio IRQ affinity.

## Stage 2 details

### Build

- Existing chain: `cross-build-sushi.sh` → `elk-crossbuild-bookworm` image. Add `-DTWINE_WITH_EVL=ON`.
- `bela-project/render.cpp`: `options.rt_cpu_cores = atoi(getenv("SUSHI_RT_CORES") ?: "1")` — switch mono/multicore without rebuild; `bench.sh` can compare both.

### Send latency in multicore mode

All workers render in parallel with a per-chunk barrier: a return track reads the **previous** chunk of its send (+1 buffer of latency on wet paths).

- `echo`, `grain`, `reverb`: +0.73 ms on a delay/reverb/granular — inaudible, no concern.
- `subroar`: part of the main sound, parallel to the dry path (`input_a`/Moses). A 32-sample offset between dry and subs can comb-filter at the crossover region. **Mitigation:** place `input_a` and `subroar` on the **same worker, in that order** — within a worker, tracks render sequentially, so `subroar` keeps seeing the current chunk, as today.

### Initial track placement (JSON `"thread": N`, no Sushi patch)

| Worker | Tracks | Rationale |
|---|---|---|
| 0 | `input_a`, `subroar` | send→return order preserved (dry/subs phase) |
| 1 | `echo`, `grain` | Dubwize + Graindr |
| 2 | `reverb`, `sampler` | reverb + sampler |

Rebalance later from Sushi's per-track timing data; the goal is to equalise the worst worker.

### Known risk to resolve first

Twine worker core affinity: check which cores the pool pins workers to (Sushi log: "Worker pool created with N cores on cpus: …"). If Twine pins to cores 0..N-1 instead of the isolated cores 1–3, a small affinity-offset patch in twine or sushi is needed (confirm against twine source once the submodule is initialised).

## Boot change — safe procedure

1. Backup `/boot/firmware/extlinux/extlinux.conf` to `extlinux.conf.bak` on the device.
2. Add a **second boot entry** keeping the original cmdline; the new default entry appends `isolcpus=1-3 irqaffinity=0` (stage 3 may extend this).
3. Reboot, verify SSH reachability and `cat /sys/devices/system/cpu/isolated` → `1-3`.
4. Recovery if unreachable: pull the microSD, restore `extlinux.conf.bak` from any computer (FAT partition), or select the fallback entry over the serial console (ttyS2).

## Validation

- Per stage: `bench.sh` at `-p 128/64/32`, **60 s minimum** (not 10 s), backend running, daemon stopped. Stage 2 success = 0 underruns at `-p 64` over 60 s with margin (Sushi per-track timings < ~70 % of the buffer budget), then push `-p 32`.
- Audio correctness after going multicore: A/B listening test (existing `tools/regression` harness) — no comb filtering on the subs path, wet paths correct with their one-buffer offset.
- `evl ps` + `ps -eLo pid,psr,rtprio,comm` checks added to `nexus-utils/status.sh` to verify every thread sits where expected.

## Amendments (discovered during execution)

1. **Sushi kill/liveness patterns.** EVL renames the sushi main thread to `sushi:<tid>:<rand>` — `pkill -x sushi`/`killall sushi` are silent no-ops. All scripts now use `pkill -f '^\./sushi( |$)'` (+ comm-regex fallback). This invalidated the first baseline run (a zombie instance held the device; benches reported spurious 0s).
2. **AUDIO_CHUNK_SIZE contract.** libsushi processes exactly `AUDIO_CHUNK_SIZE` (=64, compile-time) frames per `process_audio()` call; the reactive frontend documents that other host buffer sizes are the host's responsibility. Consequences:
   - The pre-existing `-p 128` crash (`double free`) was render.cpp writing 128 frames into 64-frame ChunkSampleBuffers. Fixed by a sub-chunk loop in render.cpp.
   - At `-p 32` with a chunk-64 build, the engine consumed 64 samples per 32-sample callback: the measured `-p 32` numbers (~25k underruns) overstate real load ~2×, and the audio at `-p 32` was temporally wrong. render.cpp now mutes with a warning when `period % chunk != 0`.
   - **Reaching the final `-p 32` target requires a libsushi+binary pair built with `SUSHI_AUDIO_BUFFER_SIZE=32`** (the chunk define is ABI-relevant: lib and render.cpp must agree). The stage-2 gate at `-p 64` uses the chunk-64 pair; the chunk-32 pair is built once `-p 64` is validated.
3. **Twine worker placement (task 6 outcome).** No twine patch needed: the EVL worker pool reads `/sys/devices/system/cpu/isolated` and auto-places workers on isolated cores (least-loaded). Requirements: `twine::init_xenomai()` must be called by the host before engine creation (else silent posix fallback pinned to cores 0..N-1), and the isolcpus set must be a single contiguous range (`1-3` parses; `1,3` would not).
4. **Serial master section.** The production config has a `post_track` (master EQ chain, 13 bands) which renders on the audio thread after the worker barrier — a serial cost that caps multicore speedup (Amdahl); candidate for attention if `-p 32` resists after rebalancing.
5. **Backend lifecycle.** The backend crashes when sushi is absent (gRPC refused), so "backend on" benches start sushi first, then the backend, and count underruns over a timed window from the live log.

## Error handling / rollback

- Boot: backup + fallback extlinux entry (above).
- Sushi binary: keep the previous binary as `sushi.pre-evl` on the device; `SUSHI_RT_CORES=1` restores current behaviour at any time.
- Stage 2 failure (unstable EVL workers, worse underruns): revert to previous binary; stage 1 gains are kept.

## Deliverables

- Updated `nexus-utils/` scripts: backend pinning, multicore-aware `bench.sh`, thread-placement checks in `status.sh`.
- `render.cpp` patch (`SUSHI_RT_CORES`) + JSON `thread` placement in the prod config.
- Rebuilt libsushi + Bela binary with Twine EVL.
- Bench results per stage appended to this document.
- SD recovery procedure (above).

## Bench results

| Stage | -p 128 | -p 64 | -p 64 (backend on) | -p 32 | -p 32 (backend on) | Notes |
|---|---|---|---|---|---|---|
| 0 (baseline, no isolation, mono) | crash† | 1122 | 487 | 25195 | — | 60 s each, daemon stopped; redone after fixing sushi kill pattern (EVL thread rename). †-p 128 aborts at startup (pre-existing crash in this binary; unrelated to audio perf) |
| 1 (isolcpus=1-3, mono) | crash† | 381 | 646 | 25599 | 26543 | 60 s each; backend-on measured via start-sushi+start-backend window (bench.sh kills sushi → backend dies) |
| 1b (+ EQ13 master, mono) | n/a | ~64‡ | — | — | — | 13× multi_filter → 1× EQ13 DPF in post_track; ‡extrapolated from 16/15 s |
| 1c (+ NXStrip consolidation, mono) | n/a | ~76‡ | — | — | — | 11 internal filters/gains → 5 NXStrip; ‡19/15 s |
| 2 (EVL multicore, rt_cores=3, chunk-64 binary) | 0 (30 s, mono) | **0** | **0** | mute§ | mute§ | Workers EVL fifo/75 on cpus 1,2,3 (auto via isolcpus); bela-audio fifo/96 cpu 3; §-p 32 needs the chunk-32 pair (64-chunk binary mutes at p<64 by design) |
| 3a (chunk-32 binary, mc, initial placement) | — | — | — | 28 | — | real run (no mute); underruns every 3.000 s after warmup |
| 3b (+ nohz_full=1-3 rcu_nocbs=1-3) | — | — | — | 18 | — | same 3 s pattern, attenuated |
| 3c (+ placement rebalance: grain isolated w/ sampler) | 0 (30 s) | 0 (30 s) | — | **0** | **0** | Graindr max spike = 45.7 % of budget every ~3 s (gRPC timings); moved off dubwize's worker → fits. sushi32 clean at 32/64/128 → single binary |

| 4 (graph extended to 4 inputs: 2 stereo + 2 mono, 9 tracks, Moses per input) | — | 0 @44.1k, 3 @48k | — | 5-11 @44.1k (run variance), ~100-200 @48k | — | placement: w0=input_a+b+subroar (phase), w1=input_c+d+grain+sampler, w2=echo+reverb; superseded by stage 5 |
| 5 (single shared Moses track: inputs = strip+sends only, routed to a `moses` bus track; 10 tracks) | — | **0** @44.1k AND @48k | — | **1, 0** @44.1k (soak 300 s: **0**), 2 @48k | — | inputs drop to ~1.5 % each; placement w0=inputs+sampler+echo, w1=moses+grain, w2=subroar+reverb. Topology invariant: `moses` (dry) and `subroar` (subs) must not share a worker with any input and both read sends at the same vintage (N−1) → dry/subs aligned by construction; wet returns are vintage-free. Whole path gains +1 period of latency (dry now goes through a send/return). Moses now processes the summed bus (musical intent: one master bass section) |

| 6 (Graindr WCET fix + zero-added-latency placement, 2026-06-11) | — | — | — | **0** (+ soak 300 s: **0**) | — | Root cause of the "3 s spike": `resample()` rebuilt a whole 2205-sample grain in ONE sample tick every 1654 samples (the 3.000 s was detector aliasing, lcm(1654-grid, chunk alignment)); fixed bit-identically (fraction-0 fast path + amortized K-per-tick grain production, graindr branch opt/flatten-grain-wcet) — device max 45.7 %→9.2 % steady-state. The previously-failed zero-latency placement (inputs+moses+subroar stacked on w0, same-chunk dry/subs, no +1 period) now soaks clean → ADOPTED in prod. Total dry latency at -p 32 ≈ 1.5 ms. 48 kHz -p 32 still ~2/60 s (not Graindr — budget headroom), prod stays 44.1 kHz |

| 7 (48 kHz campaign, 2026-06-11) | — | 0 @48k | — | best ~4/600 s @48k (see notes) | — | Systematic elimination at 48k/-p 32: sushi logs SD→tmpfs (biggest single win, ~2/min→~0.4/min) + `bela-rt-tuning.sh` appliance mode (journald volatile, noatime/commit=60, sysctls, wifi-ps — toolkit script, wired into provisioning/status). Exonerated by measurement: gRPC polling, SSH sessions, MMC card polling (no 1 Hz IRQs), kernel timers/IRQs/IPIs on isolated cores (ftrace clean), wifi association (worse with wlan down), platform scheduling (latmus 10 min on cpu3: avg 1.4 µs, **max 35 µs**, 0 overruns). Residual: ~0.4-1.9 misses/min (high run variance), integer-second event grid with ~120 ppm drift vs audio clock — an under-load memory-bus/stack interaction, NOT platform wakeup latency. Strict-zero 48k/-p 32 would need per-chunk attribution instrumentation (parked). **Sealed operating points: 44.1 kHz/-p 32 zero-latency (strict 0, prod) and 48 kHz/-p 64 (0, 2.7 ms).** |

| 8 (Dubwize ping-pong rework + per-chunk attribution, 2026-06-11) | — | — | — | best **3**/600 s @48k (dedicated `nexus-preamp-mc-48.json` placement) | — | Per-chunk profiling (toolkit `SUSHI_PROFILE=1`): misses = `process_audio` ballooning during ~100 ms memory-bus episodes (2-3× slowdown of consecutive chunks); I/O copies innocent (<4 us). DubwizeEcho reworked (branch opt/traditional-pingpong): the ping-pong feature ran TWO extra full engine instances unconditionally — replaced by input-routing+crossFeed morph on the single engine (traditional ping-pong), bit-identical at pingPong=0, device cost 18%->7.2% avg. 48k floor: binding worker avg x episode factor; with w0 capped by the zero-latency constraint (26%) episodes >=3.8x bite; 48k-dedicated placement (moses+subroar paired on w1, uniform N-1 vintage, +1 period) lowers binding to ~20% -> 3/600 s. Next lever for strict zero @48k: Hamburger float port (subroar 14.7%->~8%, output-changing, quality decision) — parked |

| 9 (Hamburger GRILL float port + oversampler rework, 2026-06-11) | — | — | — | **0/600 s @48k** 🎯 | — | hamburger branch opt/grill-float (3 commits: bit-identical coeff caching; polyphase halfband oversampler dropping zero-tap work; single-precision DC-HP+foldback — output-affecting, author listening verdict pending on tools/regression/_wav/hamburger_grill*_{A,B}.wav). Device: Hamburger 14.7%→**4.1% avg / 9.6% max**; engine main @48k: avg 23.1%, max 50.7% — episode factor needed to miss now >6×. **48 kHz/-p 32 strict zero achieved** with `nexus-preamp-mc-48.json` placement (+1 period, ~2.0 ms total dry latency). Pending merges (await author ear verdict): hamburger opt/grill-float, dubwize opt/traditional-pingpong |

| 10 (zero-latency @48k retest post-float, 2026-06-11) | — | — | — | 0/600 s then **21/900 s** → REJECTED | — | Episode waves make single 600 s windows unreliable for sealing; zerolat w0 (~20 % post-float) still not episode-proof at the 0.667 ms budget. Consequence: the stage-9 split-48 milestone was re-validated under the hardened protocol: **0/2700 s (45 min)** → SEALED. Prod stays 44.1 kHz zerolat. Validation protocol updated: sealing a 48k/-p 32 operating point requires ≥45 min clean |

| 11 (NXStrip FTZ + roar crossfade package, 2026-06-12) | — | — | — | zerolat+FTZ-only: **1106**/2700 s (rejected — denormals are a real-playing cost, not the silent-bench blocker); new soak post-package in progress | — | NXStrip: FTZ denormal guard (silence-tail bursts ×72 on host — real-world win) + `Trim` param (input trim, hard-mute snap at −60) for the roar reverb crossfade (equal-power, frontend-driven: `roar_verb_send`↗ / `roar_strip.Trim`↘, frontend branch feat/roar-reverb-crossfade). **Ghost `roar_verb` freeverb removed from all configs** (ran at defaults since forever — unintended reverb + 4 % of w0): subroar 9.4→5.4 % avg, engine main @48k zerolat: avg 23.6 %, max 52.3 %. Grind queue if soak fails: multi-send consolidation (20 sends on w0), Moses WCET pass |

| 12 (GOAL, 2026-06-12) | — | — | — | **0/2700 s @48k ZERO-LATENCY placement** 🏆 | — | The ghost-freeverb removal was the missing headroom (binding w0 stack down ~4 points; engine main max 52.3 %). **PROD SWITCHED to 48 kHz / -p 32 / zero-added-latency ≈ 1.33 ms total dry latency** (per the author's standing decision: lower latency without clicks = no-brainer). `start-sushi.sh`/`bench.sh` default `SUSHI_RATE=48000`; prod stdout moved to tmpfs; 4 h overnight prod monitor armed. The split `nexus-preamp-mc-48.json` becomes the documented fallback |

| 13 (underrun-lottery autopsy, 2026-06-12) | — | — | — | bisect A/B/C/D (rfkill, no watchdog): **0,0,0,0** — all binaries/modes/configs CLEAN | — | The post-FX "lottery" (172-559 per soak) was **wifi-stack churn**: every iwd restart / re-association (rtw88 firmware reload = USB/bus bursts) stalls audio ~0.4 ms. Proof algebra: radio-dead+watchdog-dead=0 ×4; radio-dead+watchdog-restarting-iwd=505; radio-flapping+no-watchdog=172. The audio stack (multi_send binary, 10-ch mode, FX tracks, consolidated config) is fully exonerated. Mitigations: watchdog v2 (passive sysfs probe, 5-min period, 3 strikes ≈15 min before acting); product direction = standalone hotspot AP (no foreign-network re-association) or USB-gadget control for gigs. Multi-send consolidation final numbers: w0 19.4→14.2 % |

| 14 (BigKnob dub filter, 2026-06-12) | — | — | — | **0/1200 s (rfkill strict)** | — | Final graph: 16 tracks — input punch bus (`filter` track w0, same-chunk, multi_send slot 8 flips gain_5↔gain_8 = hard clickless punch) + FX master filter (`fxmaster` w2, echo/grain/reverb rerouted through it; subroar stays direct for phase+opti; master switch = sushi bypass). w0 = 15.8 %, filter 1.0 %, fxmaster 0.9 %. Radio epoch documented by watchdog-v2 log: ~5-min link outages several times/day = DFS evacuations on the dev AP (Livebox ch 5540); fix = non-DFS channel (36-48) or the planned standalone-hotspot product mode. iwd background/roaming scans disabled (appliance knob #5) |

| 15 (NJD siren + Frankenstein-build autopsy, 2026-06-12) | — | — | — | first soak **1106**/1200 s → root-caused → re-soak **0/1200 s (rfkill strict)** 🎯 | — | Final graph: 17 tracks — `siren` source track on w1 (`siren_dsp`, uid `DBT NJD Siren-1`) + 3 sends → echo/verb/grain returns, webapp-driven (gain floor 0). The 1106 failure was NOT the graph: the deployed Siren.so had been built on the VPS's stale rsync'd tree (no `.git`, engine one commit behind, dpf submodule of unknown vintage) — that Frankenstein binary emitted a 1.000 s **wall-clock** interferer (~1 underrun/s, phase-locked to sushi start, ~8 ppm drift vs audio clock = userspace timer signature); a scp-patched rebuild on the same tree even corrupted the heap at startup. Same commit rebuilt from a **fresh git clone**: 0 underruns in the exact failing cell. Bisection algebra (4 cells): old .so dirty regardless of rfkill/`--disable-led` (406, 424/480 s); fresh .so clean everywhere. End-of-soak malloc abort = the known SIGTERM teardown bug. Bonus real fix shipped: siren lacked FTZ (all analog states decay exponentially to zero after every trigger ≈ 80 s of denormal dwell per use) — armed unconditionally in run() (no thread_local: avoids dynamic-TLS allocation on the EVL oob thread), njd-siren-dpf `93e865b`+`ac9aec0`. Rule enshrined: plugin cross-builds ONLY from fresh clones, never scp-patched trees |

**Zero-added-latency attempt (negative result, 2026-06-10):** stacking the whole dry chain on one worker (inputs→moses→subroar on w0, same-chunk reads) benches 0/60 s but soaks at **98/300 s** at -p 32 — the w0 peak stack (Hamburger+Moses+inputs+serial) collides ~20×/min. Latency math favours keeping the +1-period topology anyway: -p 32 with +1 ≈ 2.2 ms total dry latency < -p 64 with zero added ≈ 2.9 ms. Re-try only after the Graindr spike fix frees headroom.

**Final state (6-track graph): the full production graph runs at -p 32 (0.73 ms/buffer), 3 EVL workers + isolation + nohz_full, zero underruns over 60 s with the backend running; a 300 s soak showed a single residual underrun (1 event / ~413k callbacks).** Production defaults flipped: `start-sushi.sh` = `-p 32`, `SUSHI_RT_CORES=3`; deployed binary = chunk-32 build (fallbacks `sushi.chunk64`, `sushi.pre-evl` kept on device); `nexus-utils/provision-bela.sh` replays the full setup on a fresh device. Per-track placement: worker 0 = input_a+subroar (phase-locked pair), worker 1 = grain+sampler, worker 2 = echo+reverb. Residual risk: Graindr's periodic 45 % spike is intrinsic (plugin-side); it fits now but is the first thing to re-check if the graph grows — see the plugin-optimization backlog.
