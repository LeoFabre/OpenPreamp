# JUCE desktop port — epic architecture design

**Date:** 2026-07-21
**Status:** design (approved for spec) — **epic-level**. Each story gets its own detailed spec when it
is picked up; this document fixes the architecture decisions they all depend on.
**Scope:** Epic 7 (stories 7.1–7.6), realizing PRD **FR-32**.
**Execution order:** runs **immediately after Epic 2** — `1 → 2 → 7 → 3 → 6 → 4 → 5`.

## Context

nexus-preamp today runs only on a Bela PocketBeagle2. Anyone who wants to hear the product must buy
the hardware. This epic makes the same audio engine run as a cross-platform desktop application, so
the stack can be evaluated with nothing but a computer and whatever sound card is already in it.

The engine is not reimplemented and the DSP is not forked. The desktop application is a **second
host** for the existing engine, and the existing webapp remains the only user interface.

### The coupling is already small — this reframes the whole effort

The original assumption was that the codebase needed modularizing into a library before a second host
was possible. **It does not.** A survey of the engine (2026-07-21) found that `render.cpp` is the only
file in the tree that touches the Bela API — `BelaContext`, `audioRead`, `audioWrite`. All the DSP
under `native-preamp/dsp/` and the whole of `InputCore.h` are already platform-agnostic and
header-only.

The total platform coupling is **557 lines across three files**:

| File | Lines | Coupling | Disposition |
|---|---|---|---|
| `native-preamp/render.cpp` | 165 | Bela API | replaced by a JUCE host; the Bela one stays |
| `native-preamp/ControlServer.h` | 338 | POSIX sockets | works on Linux/macOS; Windows needs Winsock |
| `native-preamp/Config.h` | 54 | compile-time channel map | becomes a runtime configuration |

`native-preamp/dsp/MeterShm.hpp` already guards its POSIX shm behind
`#if defined(__unix__) || defined(__APPLE__)` with no-op fallbacks, so the abstraction seam exists —
but on Windows it currently degrades silently to no metering at all.

**Consequence for sequencing:** the coupling is 557 lines *today* and every subsequent epic adds to
it. Porting immediately after Epic 2 ports the minimum possible, and turns "new DSP stays
platform-agnostic" from an intention into a rule that is continuously tested. This is why Epic 7 runs
before Epics 3, 6, 4 and 5 despite the hardware appliance being the actual product.

### Decisions locked in (from brainstorming)

- **Patchbay with internal loopback.** The engine wants 10 inputs and 10 outputs (A/B stereo, C/D
  mono, two stereo FX returns; master, booth, two stereo FX sends). A typical desktop interface has
  two. The user maps each engine channel to a physical channel **or to an internal bus**, so FX sends
  can loop back to FX returns inside the application. Someone with a 2-in/2-out interface still hears
  the FX loops work. Unmapped channels are cleanly silent.
- **The same Rust bridge, launched as a child process.** The JUCE application bundles the bridge
  binary and supervises its lifecycle. Same Rust code as on the Bela, same SPA, same wire protocol —
  **zero duplication**, which was the explicit constraint. Rejected: reimplementing the bridge surface
  in C++ inside JUCE (two implementations of gRPC-Web, the graph model and sample upload, guaranteed
  to drift) and a native JUCE UI (two complete UIs to maintain).
- **Windows metering gets a real backend.** A named-file-mapping backend is added to `MeterShm.hpp`
  and to its Rust mirror `webapp/backend/src/meters.rs`, keeping the architecture identical on every
  platform: RT-safe lock-free writes, decoupled reader, same binary layout. macOS needs nothing (it
  has POSIX shm). Rejected: carrying meters over the control socket — that violates the documented
  invariant that metering never shares the control path, which exists because metering bursts have
  OOM-killed the engine before.
- **Context-awareness is server-side.** The bridge exposes `GET /api/capabilities` (platform,
  whether audio-device routing is available, …) and the webapp renders accordingly. One SPA artifact,
  no build-time variants, no fragile client-side detection.
- **Sample rate and buffer size are user-configurable** from the JUCE window, not forced by the
  application. This resolves what was an open question: the engine runs at 44.1 kHz on the Bela, but
  every DSP module already takes `setSampleRate`, so the desktop host runs at whatever the user picks.
  JUCE's `AudioDeviceSelectorComponent` provides device, rate and buffer-size selection idiomatically.
- **The JUCE UI is a launcher, not a control surface.** It is a small window with: audio device
  settings (device, sample rate, buffer size), the reachable URLs, and an **Open in browser** button.
  All actual control stays in the web app — this is what keeps "no second UI" true.
- **Optional password, deliberate network exposure.** Authentication is **opt-in, never forced** — the
  convention of rackable DSP (Q-SYS, Lake, Galileo), where security is the operator's choice. The bind
  address is configurable from the JUCE window.

  But *optional password* combined with a `0.0.0.0` default would mean **open by default on every
  user's network** — a product of the two decisions that neither one intends. So the default is
  separated by host:
  - **Desktop binds `127.0.0.1` at first run.** Opening to the network is a visible, deliberate click
    in the JUCE window, which *offers* to set a password at that moment — offers, does not impose.
    Nothing forced, nothing silent.
  - **The Bela keeps `0.0.0.0`**, unchanged from today. The rack-DSP analogy holds there: a dedicated
    appliance on a controlled show network. It does not hold for a laptop on café WiFi, which is why
    the default differs.

  This is a difference in *default configuration*, not in bridge behaviour — one code path, a different
  starting value per host. It is not the kind of divergence that rots. **The appliance is therefore
  unaffected: no password is imposed on the Bela and no setup step is added to a device whose selling
  point is booting straight into a playable state.**

## Architecture

```
                 ┌──────────────── Bela ────────────────┐
                 │  render.cpp  →  InputCore  →  DSP    │
                 └──────────────────────────────────────┘
                                    ▲
                  the same InputCore and the same DSP
                                    ▼
   ┌───────────────────── desktop (JUCE app) ─────────────────────┐
   │  JUCE audio host → patchbay → InputCore → patchbay → device  │
   │  child process: nexus-bridge (Rust) → SPA → webapp           │
   └──────────────────────────────────────────────────────────────┘
```

The **host contract** extracted from `render.cpp` is the seam: a host supplies a block of input
channels and receives a block of output channels, and owns nothing else. `InputCore` is unchanged by
this epic. The Bela host is not rewritten — it is refactored to sit on the same contract, so both
hosts stay honest and the Bela path cannot silently diverge.

The **patchbay** sits on both sides of `InputCore`, translating between engine channel indices (fixed,
0-based, as `Config.h` defines them) and device channel indices (variable, whatever the user's
interface offers) plus internal loopback buses. This is the only new audio-path component in the
epic, and it must be RT-safe like everything else in `process()`.

## Story decomposition

Each story produces working, testable software on its own.

- **7.1 — Host abstraction + JUCE skeleton, fixed stereo I/O.** Extract the audio-callback contract
  from `render.cpp`; both hosts drive the same `InputCore`. Deliverable: the engine runs in a JUCE
  application on the default audio device, parameters at their defaults. No bridge, no patchbay.
  First sound out of a PC.
- **7.2 — Control and meter portability.** Winsock backend for `ControlServer`; named-file-mapping
  backend for `MeterShm.hpp` and `meters.rs`. Deliverable: control and metering work on all three
  platforms with an identical binary layout.
- **7.3 — Patchbay: runtime channel map + internal loopback buses.** `Config.h` moves from
  compile-time constants to runtime configuration. Deliverable: a 2-in/2-out interface makes the FX
  loops audible.
- **7.4 — Bridge as a supervised child process + launcher window.** The JUCE app bundles and supervises
  the bridge; `GET /api/capabilities` is added; the window lists the reachable URLs (localhost plus one
  per network interface) with an **Open in browser** button. Deliverable: the ordinary webapp opens and
  drives the desktop engine.
- **7.5 — Optional bridge authentication + configurable bind address.** An opt-in password on the
  shared Rust bridge; desktop defaults to `127.0.0.1` and exposes a visible control to open the
  network, which offers to set a password at that moment. Deliverable: the rig is drivable from a
  phone on the same network, and is never exposed there without the user having chosen it.
- **7.6 — Routing UI in the webapp.** The patchbay becomes configurable on screen, shown only when
  capabilities declare it. Deliverable: the user picks their inputs and outputs.
- **7.7 — Packaging and distribution.** Win/macOS/Linux installers bundling app + bridge + SPA.
  Deliverable: a downloadable artifact.

**Dependencies:** 7.1 and 7.2 are independent and may run in parallel. 7.3 depends on 7.1. 7.4 depends
on 7.2. 7.5 depends on 7.4. 7.6 depends on 7.3 and 7.4. 7.7 depends on everything.

**The network-opening control ships in 7.5, not 7.4.** Story 7.4's window lists the reachable URLs and
opens a browser; the ability to *bind beyond localhost* is delivered by 7.5, together with the password
it offers. Splitting them that way removes the ordering hazard at the source: there is never a build in
which a user can expose the bridge to their network with no protection available to them. 7.5 must
still land before 7.7 — no installer ships a network-exposure control without its password.

**7.7 is the only serious candidate for deferral.** Without it the epic is still usable by anyone who
can compile — enough to validate the architecture, but not enough to reach "everyone", which was the
stated goal.

## Constraint this epic imposes on the rest of the roadmap

From the moment story 7.1 lands, **all new DSP must stay platform-agnostic**, and `render.cpp` must
remain the only Bela contact point. This is cheap to hold and expensive to recover once lost. Story
2.3 (talkover) already satisfies it by construction — `nx::TalkoverDucker` has no Bela, shm or
network dependency, deliberately.

## Out of scope

- **Plugin formats (VST3/AU/CLAP).** This is a standalone application. The tree once carried DPF VST3
  plugins; they were removed when the native engine landed. Rebuilding a plugin target is a different
  product decision, not a prerequisite for hardware-free evaluation.
- **Bit-exactness between the Bela and desktop builds.** Different compilers and sample rates make
  this an unreasonable bar. The target is the same DSP source producing the same behaviour, not
  identical floats.
- **The appliance work (Epic 5).** Read-only root, `.swu` updates and the flashable image are
  Bela-specific and untouched by this epic.

## Open questions for the story specs

1. ~~**Does authentication become mandatory on the Bela?**~~ **RESOLVED 2026-07-21 (Leo).** No. The
   password is **opt-in on every host**, following rackable-DSP convention. Exposure is handled by the
   *default bind address* instead: desktop starts on `127.0.0.1` and opening to the network is a
   deliberate click that offers a password; the Bela keeps `0.0.0.0` as today. **Epic 5 is unaffected**
   — no password is imposed on the appliance and no setup step is added to it.
2. **What the password protects — RESOLVED 2026-07-21 (Leo): everything, as one unit.** The SPA, the
   REST API (including `POST /api/samples/upload`), the gRPC-Web control surface **and `/ws/meters`**.
   A partially-protected surface protects nothing.

   Metering is included despite being a high-rate path, because **authentication happens at connection
   time, not per frame**: the WebSocket upgrade request carries the credential, and once the socket is
   open the meter frames cost exactly what they cost today. This is what removes the only real argument
   for exempting it.

   **Still open for story 7.5:** where the password is stored per platform, what hashing is used, and
   what happens to sessions already open when the password changes.
3. **Untested at non-44.1 kHz.** Sample rate is now user-configurable, but every soak, every
   regression figure and every RT budget in this project was measured at 44.1 kHz. Running at 48 or
   96 kHz is *plausible* — every DSP module takes `setSampleRate` — but it is unexercised. Story 7.1
   must actually verify the DSP at the rates it lets users pick, not merely expose the control.
4. **Block size and RT expectations.** The Bela runs `-p16` (0.33 ms) on an isolated core. A desktop
   host guarantees nothing comparable, and the user can now choose a buffer size that will not hold.
   The story specs must state the desktop performance target, and must not present it as equivalent
   to the appliance's.
5. **Bridge child-process lifecycle.** Port selection when :8080 is taken, orphan cleanup on crash,
   and whether the user can point the app at an already-running bridge. **Resolve in story 7.4.**
