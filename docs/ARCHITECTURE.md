# nexus-preamp — Architecture

> Human-readable architecture guide for makers and contributors.
> The **authoritative, terse contract** is the architecture spine at
> `_bmad-output/planning-artifacts/architecture/architecture-nexus-preamp-2026-07-15/ARCHITECTURE-SPINE.md`
> — every `AD-n` referenced here is defined there with its exact Binds / Prevents / Rule.
> This document explains the *why* and the shape; the spine is the *what you must not break*.

## What nexus-preamp is

A live preamp / effects appliance built on a **Bela Gem Multi** (a HAT on a PocketBeagle2 —
aarch64, 442 MB RAM, Debian Bookworm, real-time EVL kernel). It runs a native C++ DSP engine at
44.1 kHz with a `-p16` block (0.33 ms) and **zero underruns**, controllable from a web UI, a physical
control surface, and MIDI. The design goal is a robust, updatable, **source-available appliance** anyone can
reproduce — PCBs are header-pins/through-hole only (no SMT assembly), and the whole software stack is
reproducible.

## The big picture — four components, two planes

nexus-preamp is a **single-process real-time audio graph** (pipes-and-filters) with a hard split
between the **audio plane** (real-time, never blocks) and the **control plane** (everything else).
Four components own distinct responsibilities and never reach across each other's boundaries (`AD-1`):

```mermaid
graph TB
  subgraph client[Clients]
    WEBAPP[React webapp<br/>pure client]
    MIDIDEV[USB-MIDI device]
    PICO[Pico control surface<br/>pots + LEDs]
  end
  subgraph bela[Bela device]
    BRIDGE[nexus-bridge · Rust :8080<br/>control aggregator + persistence + meter fan-out]
    ENGINE[native-preamp · C++<br/>the RT audio graph]
    SHM[(shm /dev/shm/nexus-meters)]
    DATA[(/data · writable)]
  end
  WEBAPP -->|gRPC-Web control| BRIDGE
  WEBAPP -->|WS meters| BRIDGE
  MIDIDEV -->|ALSA seq| BRIDGE
  BRIDGE -->|control socket| ENGINE
  PICO <-->|I2C direct| ENGINE
  ENGINE -->|writes| SHM
  SHM --> BRIDGE
  BRIDGE <--> DATA
```

| Component | Home | Role |
| --- | --- | --- |
| **Native engine** | `native-preamp/` (C++) | The DSP graph. `process()` is the only real-time entry point. Owns the parameter state of record. |
| **Bridge** | `webapp/backend/` (Rust, `:8080`) | Control aggregator for network clients, persistence owner, meter fan-out, USB-MIDI-in host, serves the SPA. |
| **Webapp** | `webapp/frontend/` (React/TS) | A pure client. It talks only to the bridge, never to the engine. |
| **Pico control surface** | RP2040 firmware | Physical pots + LEDs. A control **peer**: talks to the engine over I2C, optionally to a PC over USB-MIDI. |

## The one contract everything shares: `ParamId`

The keystone of the whole system is a **single flat parameter registry** (`AD-4`). Every controllable
value in the engine is a `ParamId` addressed as `setParam(ParamId, norm)` where `norm` is normalized
`0..1` (the send-gain law puts `0.8333` at 0 dB). The current value of every param is mirrored in an
atomic array `paramNorm_[]`, readable from any thread. Defaults come from `defaultNorm()` /
`applyDefaults()`.

This registry is **the** contract: the bridge, the webapp, the firmware, and the preset files all
derive their addressing from it. No surface invents its own ids or scales. Two consequences worth
internalizing before you touch anything:

- **A `ParamId` name's meaning is frozen for the life of that name** (`AD-4`). If you need to re-curve
  or rescale an existing parameter, you introduce a *new* name and bump the preset `schema_version` —
  you never silently redefine an existing one, or every saved preset would recall wrong.
- Param ids are **lowercase strings** internally (`gain`, `wet`, `room_size`). The kept VST3 plugins
  expose display names (`HP Freq`, `EQ Low`) — that surface is reference-only; don't mix the two.

## Control plane — how anything changes the sound

Every control source converges on the `ParamId` surface and then onto the real-time thread through a
disciplined queue structure (`AD-9`, `AD-3`). Sources: the webapp (gRPC-Web), USB-MIDI-in (ALSA),
Pico pots (I2C), and preset recall.

```mermaid
graph LR
  WEBAPP[webapp] -->|gRPC-Web| BR[bridge]
  MIDI[USB-MIDI-in] -->|ALSA seq + midi-map.json| BR
  RECALL[preset recall] --> BR
  BR -->|control socket| P_A[ControlServer thread]
  PICO[Pico pots] -->|I2C| P_B[engine I2C thread]
  P_A -->|SPSC queue A| DRAIN[drainParams · audio thread]
  P_B -->|SPSC queue B| DRAIN
  DRAIN --> STATE[paramNorm_ · source of truth]
```

The real-time rule is strict: **nothing blocks in the audio thread** (`AD-2`) — no malloc, lock,
syscall, file I/O, or disk logging inside `process()` or anything it calls. So control never runs *on*
the audio thread; it is *drained by* it.

To let several sources feed the single real-time consumer without a lock, each producer owns its **own
SPSC (single-producer/single-consumer) queue**, and the audio thread drains all of them per block
(`AD-3`). This is deliberately **not** a multi-producer (MPSC) queue — an MPSC would add CAS contention
on the audio thread. Today there are two producers:

- **Queue A** — the `ControlServer` socket thread, fed by the bridge (so: webapp + USB-MIDI-in + recall).
- **Queue B** — a non-real-time **I2C-master thread hosted inside the engine process** (`AD-11`), fed
  by the Pico's pots. It is bidirectional: it also reads `paramNorm_[]` and the meter shm and pushes
  them back to the Pico over I2C, which is what drives pot-takeover and the LEDs. Direct-to-engine
  ingest means physical control keeps working even if the bridge dies.

**Drain order is deterministic — A then B each block** — so an actively-moved physical pot wins a
same-block tie. Each ring is bounded and non-blocking (coalesces to the latest value per `ParamId` on
overflow). When two sources fight over one param (webapp said one thing, the operator turns the knob),
**pot-takeover** resolves it: a small state machine per pot (SYNCED / DIVERGED, convergent value
scaling, ~2 % snap) prevents parameter jumps. Preset recall resets those baselines so a stationary pot
never fights a freshly recalled value.

### MIDI mapping

USB-MIDI *input* devices plug into the Bela's USB (via a powered hub) and are read Linux-side by the
bridge over ALSA seq (`AD-10`). The bridge applies a **device-global** mapping file
`/data/nexus/config/midi-map.json` (external CC/note → `ParamId`), edited from the webapp with a
MIDI-learn UI. Mapping is intentionally **not** part of a preset — your controller layout shouldn't
change when you load a different sound. (Separately, the Pico can itself act as a USB-MIDI controller
*for your PC* — that's the host-link's second personality, `AD-8`, post-MVP.)

## Audio plane — the signal path

The engine gathers inputs, runs per-input strips and a fan-out of sends, sums a master bus, and writes
two stereo outputs. Inputs A and B are stereo; C and D are mono (`AD-13`):

```mermaid
graph TB
  IN[in: A stereo, B stereo, C mono, D mono] --> STRIP[4 × input strips]
  STRIP --> FAN[per-input send fan-out · sendNorm_ 4×8 slots]
  FAN --> DRY[dry / Moses path + BigKnob punch]
  FAN --> ECHO[echo · Dubwize]
  FAN --> GRAIN[grain · Graindr]
  FAN --> VERB[reverb · Freeverb]
  FAN --> ROAR[subroar · mono by convention]
  FAN --> FXA[FX A external loop → return strip]
  FAN --> FXB[FX B external loop → return strip]
  DRY --> SUM[master bus sum]
  ECHO --> SUM
  GRAIN --> SUM
  VERB --> SUM
  ROAR --> SUM
  FXA --> SUM
  FXB --> SUM
  SUM --> EQ[MasterEq]
  EQ --> LIM[MasterLimiter + detail-preserving clipper]
  LIM --> MASTER[Master out · stereo + gain]
  LIM --> BOOTH[Booth out · stereo + booth_gain]
```

**Stereo contract** (`AD-13`): A/B carry true L/R end-to-end through strips, dry/Moses, and every FX;
C/D fold to centre; **subroar (sub-bass) stays mono by DSP convention** (documented, not an accident).
Send buses are stereo, and per-block scratch buffers are bounded by `kMaxBlock` on the stack — no heap
in the audio path. The **Booth** output owns its own channel pair on spare Gem Multi outputs and its
own `booth_gain`; it is program-derived at its own level, not a hard clone of Master.

The DSP is **header-only** and, unusually, some contract headers (`MeterShm.hpp`, `DenormalGuard.hpp`)
are **intentionally duplicated per module** (`AD-6`). Do not "DRY" them — the duplication keeps
real-time modules decoupled. Any DSP or RT change must pass the verification gate (`AD-19`): the host
A/B null-test regression + the per-plugin perf harness under `tools/`, and the on-device underrun soak
(`nexus-utils/bench-native.sh`, `soak-matrix.sh`). **Zero underruns is non-negotiable**, and you must
bench on the A53 device — the on-device GCC does not auto-vectorize like clang on a Mac, so Mac numbers
mislead.

## Metering — a separate lane, never gRPC

Meters never travel over gRPC (it allocates per update and has OOM-killed processes in the past).
Instead the engine writes per-block into POSIX shared memory `/dev/shm/nexus-meters` (magic `NXMT`,
32 slots × `{frame_counter, flags, float values[8]}`) with lock-free atomic stores (`AD-5`). The bridge
maps that segment and streams binary frames over `GET /ws/meters`; the Pico's LEDs are fed the same
data over I2C. Readers use an **even/odd seqlock with retry** to avoid torn reads, and the slot map
(currently 0 = Moses, 7 = master limiter, 8 = siren LED are populated) has a single source of truth
mirrored in `webapp/frontend/src/lib/meters.ts`.

## Persistence, presets, and the appliance

Everything writable lives on a dedicated `/data` partition; the OS root is **read-only** (`AD-14`).
This is what makes a yanked power cord non-corrupting and updates safe.

```text
/            (read-only root, overlay-tmpfs)   # immutable app code
/data        (writable, grows on first boot)
  samples/                     # sample library (uploads, indexes, backups)
  nexus/
    presets/                   # preset JSON (AD-12)
    config/
      midi-map.json            # global MIDI mapping (AD-10)
      update-pubkey.pem        # update signature key (AD-16)
      network/                 # bind-mounted into NetworkManager
    logs/
    app/
      v<X.Y.Z>/{bin,dist,nexus-utils}
      current -> v<X.Y.Z>      # services follow this symlink (AD-15)
      previous -> v<older>     # rollback target
```

**Presets** (`AD-12`) are structured, versioned JSON owned by the bridge (off the real-time path).
A preset captures parameters *and* routing (a preset with no routing section is invalid), keyed by
`ParamId` name. Recall uses **replace semantics** — apply the full `defaultNorm()` vector, then overlay
the preset — so recall is deterministic and forward-compatible (unknown keys ignored, absent keys land
on defaults). Samples are referenced **by name** and resolved against `/data/samples` on import; a
missing sample warns rather than crashes. Factory reset is just the full defaults vector.

**Updates** (`AD-16`) are offline, signed `.swu` packages verified by SWUpdate in local mode. A new
version is unpacked to `/data/nexus/app/v<new>/` and activated by an **atomic symlink flip** of
`current`, with `previous` kept for rollback. A failed post-update health check rolls back
automatically. Crucially, services reference `/data/nexus/app/current` **from day one** (`AD-15`) — the
`deploy-webapp.sh` script and its `/opt/nexus` layout are the *dev* path, never the appliance runtime,
and the two must not be conflated. `STATIC_DIR` is pinned once at bridge startup so a redeploy can't
serve a new UI bundle from an old binary.

**Resilience** (`AD-17`): systemd runs `nexus-engine` and `nexus-bridge`; the bridge is ordered
`After=` the engine but not bound to it, so the web UI and meters survive an engine crash, and a dead
engine is restarted (health-gated, 5 failures / 60 s).

> **Security note:** for the MVP the bridge on `:8080` assumes a **trusted local network** (your LAN or
> the device's own access point) — the control, upload, update, and factory-reset endpoints are
> unauthenticated. Add authentication before exposing the device to any untrusted network.

## The physical control surface

The Main Module's control electronics are hosted by an **RP2040 (Pi Pico)** and follow a
header-pins/through-hole, no-SMT fabrication rule so anyone can reproduce the board:

- Pots are scanned through a CD4067 mux; 240 level LEDs + status RGBs are driven by 3× HT16K33 on the
  Pico's second I2C bus.
- The Pico talks to the Bela over **I2C** (Bela master, Pico slave), targeting Fast-mode+ (1 MHz) with
  a **400 kHz fallback** (`AD-11`) — RP2040 hard-I2C clock-stretching is a real risk, validated early.
- Inter-module expansion uses **CAN 2.0B** (post-MVP satellites); the Main Module provisions two CAN
  ports with auto-termination now.
- The **host-link is a transport abstraction** (`AD-8`): the same firmware speaks I2C to the Bela
  (production) or USB-MIDI to a PC (post-MVP), with control logic (pot scan, takeover, mapping) kept
  transport-agnostic.

All wire addressing derives from a **single protocol-constants header** (`AD-18`) that generates the
firmware and webapp/bridge copies, with a version handshake at connect and a sync check enforced in the
build — so an updated engine and an un-reflashed Pico can't silently misroute a control.

## Building and deploying

Four build targets, each with its own method — never mixed (`AD-7`):

| Target | How |
| --- | --- |
| Native engine | Built **on-device** with g++ (`make -C /root/Bela PROJECT=native-preamp`). Also cross-buildable for `.swu` (Piece-3 CI). |
| Bridge | **Cross-built on a VPS** (rust:1 container), never on-device. |
| Webapp (SPA) | Vite (`tsc -b && vite build`). |
| Pico firmware | Built from the shared protocol header (`AD-18`) as a release artifact. |

Dev iteration deploys via `deploy-webapp.sh`; device ops scripts (start/stop, bench, provisioning) live
in `nexus-utils/`. See `CLAUDE.md` and `project-context.md` for the operational details and the
real-time footguns (never log an RT process to the SD card; never `pkill -x` the EVL-renamed thread).

## Where things live

```text
native-preamp/           # C++ RT engine — header-only DSP in dsp/, params in Params.h, InputCore.h, render.cpp
webapp/backend/          # Rust bridge — main.rs, control_channel.rs, graph_model.rs, meters.rs, ...
webapp/frontend/         # React SPA — components/PreampModules/, stores/, lib/{sushi,meters}.ts
nexus-utils/             # device operational scripts (mirrored to the Bela)
hardware/                # Main Module faceplate + PCB (Fusion 360 + DXF)
docs/superpowers/specs/  # design specs (control-connectivity CAN, appliance foundation, update, pot-takeover)
```

## Roadmap / deliberately deferred

The spine's `Deferred` section is the authority; in brief: the concrete I2C frame format (goes into the
`AD-18` header, must survive the 400 kHz fallback); satellite modules over CAN; OS-level A/B-root OTA;
the powered-USB-hub BOM and rear USB port layout; USB-MIDI-to-PC controller mode; loudspeaker-management
DSP (explicitly parked); and bridge authentication (required before any network exposure).

---

*Generated from the nexus-preamp architecture spine (2026-07-15). Keep this document in sync with the
spine when invariants change; the spine's `AD-n` blocks are the contract, this file is the explanation.*
