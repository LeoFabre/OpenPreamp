# OpenPreamp

A dub sound-system preamp and effects unit: four inputs, a multiband "Moses" compressor, onboard
effects (Dubwize echo, grain delay, Sub Roar, reverb, a big-knob punch filter, a siren and a sampler),
two physical FX loops, and protected master and booth outputs, all controlled from a web app on a phone,
tablet or computer.

It runs two ways, from the same audio engine:

- **The desktop app** (macOS 11+ universal, Windows x64): uses your computer's audio interface; its window
  is the web app itself, which a phone or another computer can also open over the network.
- **The appliance**: a Bela PocketBeagle 2 (real-time Linux, 0.33 ms audio blocks) inside a hardware unit,
  with a physical faceplate of pots and LEDs. The same web app controls it over the network.

OpenPreamp is **source-available** (PolyForm Shield 1.0.0, see [Licence](#licence)), not open source.

## What is in the box

| | |
|---|---|
| **Inputs A–D** | gain, 3-band EQ, two FX-loop sends, a noise gate each; A/B stereo, C/D mono mics |
| **Moses** | 4-band multiband compressor, per-band level and kill, crossover editor |
| **Parametric EQ** | four full-range bells on the master bus |
| **Effects** | Dubwize echo, grain delay, Sub Roar (sub distortion), reverb with an LFO-swept filter, big-knob punch filter, siren, sampler |
| **Outputs** | master and booth, each with its own limiter and clip stage; 13-band master EQ |
| **Control** | web app (live meters, MIDI learn), optional password, physical faceplate on the appliance |

## Getting it

**Desktop:** download the latest installer from the Releases page (`.pkg` for macOS, signed and
notarized; `setup.exe` for Windows). On Windows, SmartScreen may ask: *More info → Run anyway*. Windows
audio is WASAPI / DirectSound for now (ASIO comes in a later release). Open the app, pick your audio
interface in Settings › Audio. `desktop/README.md` covers everything the desktop app does.

**Appliance:** there is no flashable image yet; building one is described below and in
`docs/superpowers/specs/` (the "shippable appliance" effort).

## Architecture

```
web app (webapp/frontend, React)
      │  gRPC-Web (sushi_rpc-compatible) + REST + WebSocket (meters)
      ▼
bridge (webapp/backend, Rust)   ── serves the web app, persists settings, MIDI, password
      │  6-byte TCP control frames on 127.0.0.1:51099
      ▼
audio engine (native-preamp/, C++17, header-only DSP in dsp/)
      ├── Bela host: render.cpp, real-time thread on an isolated core
      └── desktop host: desktop/ (iPlug2 window + RtAudio), spawns the bridge
```

Meters travel through shared memory (`dsp/MeterShm.hpp`), never through gRPC. Parameter values on the
wire are normalized 0..1; their laws live in `native-preamp/Params.h`.

## Building

### Desktop app

Requirements: CMake 3.22+, Ninja, Rust (stable), Node.js with npm; full Xcode on macOS, MSVC on Windows.

```sh
git submodule update --init --recursive
./desktop/scripts/build-app --test     # macOS: bridge + web app + app, then the tests
./desktop/scripts/run-app              # launch it
```

On Windows, and for the plain CMake steps, see `desktop/README.md`. Release packaging is
`desktop/scripts/macos-pkg` and the Inno Setup script in `desktop/resources/installer/`, both run by CI.

### Engine tests (any machine with a C++17 compiler)

```sh
make -C native-preamp/tests                       # DSP unit tests
tools/crossbuild/build-tests.sh run-all           # every tools/regression/native_* test, aarch64 under qemu
```

The bridge has its own: `cargo test` in `webapp/backend`.

### Appliance (Bela)

The engine is built on the device itself. `tools/rebrand/deploy-openpreamp.sh` builds the whole stack
from this tree and installs it on a Bela (engine, cross-built bridge, web app), phase by phase:
`tree`, `spa`, `bridge`, `engine`, `deploy`, `verify`. Its header lists the variables to set (the
device address and a Linux build host for the bridge). `nexus-utils/provision-bela.sh` sets up the
real-time kernel options on a fresh device. The real-time rules (isolated cores, no logging to the SD
card) are in `CLAUDE.md`.

The faceplate firmware (Raspberry Pi Pico) is in `firmware/control_surface/`, the hardware design files
in `hardware/`.

## Repository layout

| Path | |
|---|---|
| `native-preamp/` | the audio engine: `InputCore.h` (the signal graph), `dsp/`, `Params.h`, Bela `render.cpp` |
| `third_party/dubplex-siren-core/` | the siren circuit model (submodule) |
| `webapp/backend/` | the bridge (Rust) |
| `webapp/frontend/` | the web app |
| `desktop/` | the desktop host (iPlug2, submodule in `desktop/iplug2`) |
| `firmware/`, `hardware/` | faceplate firmware and hardware |
| `tools/` | regression tests, cross-build, audition and deploy scripts |
| `docs/superpowers/specs/` | design documents, one per feature |

## Licence

OpenPreamp is **source-available** under the **PolyForm Shield License 1.0.0** (`LICENSE`, and a copy
in `hardware/` so the design files can travel alone). The whole tree is covered: engine, bridge, web
UI, desktop host, device scripts and hardware. In one sentence: use it, build it, change it, share it,
for yourself or commercially, except to compete with the maintainer's products. The reason, in the
maintainer's words: anyone may contribute, or fork it for their own needs, but nobody gets to take all
of this work, pour money into it and outrun the project with its own seed. That one clause is why the
word is "source-available" and not "open source".

Contributions need a signed contributor licence agreement (`CLA.md`, handled by the CLA assistant on
the first pull request; see `CONTRIBUTING.md`). It is a licence grant, not a copyright assignment: it
is what lets contributed code also ship in **Dubplex Audio Siren-1**, the proprietary plug-in that
shares the engine's siren circuit model, and lets the project change licence later if it ever must.

Third-party components keep their own terms, listed in `NOTICE` (and `desktop/NOTICE` for the desktop
host): Freeverb (public domain), the Dubwize echo derived from StrangeReturns (Apache 2.0), iPlug2,
WDL and NanoVG (zlib), RtAudio / RtMidi (MIT), nlohmann/json (MIT), `dr_wav` / `dr_flac` / `dr_mp3`
(public domain / MIT-0), Roboto (Apache 2.0), Manrope (SIL OFL 1.1), Univox Dubplex (CC0). The decision
and the options it beat are in `docs/superpowers/specs/2026-10-25-licensing-shield-cla-decision.md`.
