# Contributing to OpenPreamp

OpenPreamp is a dub preamp and effects system: a native C++ engine on a Bela
PocketBeagle2, a Rust bridge, a React web UI, a desktop host for macOS and
Windows, and the hardware that goes around it. It is **source-available** under
the PolyForm Shield License 1.0.0 (see `LICENSE`): use it, build it, change it,
share it, for yourself or commercially, except to compete with the
maintainer's products. Read the licence once before contributing; it is short.

## Before your first pull request

1. **Sign the CLA.** The first pull request you open gets a comment from the
   CLA assistant with a link; sign once and it covers everything after. The
   text is in `CLA.md`: a licence grant, not a copyright assignment. Without a
   signature nothing can be merged, because parts of the engine also ship in a
   proprietary product and the project must be free to relicense later.
2. **Open an issue first for anything that is not a small fix.** The audio path
   runs at a 0.33 ms budget on an isolated core, the control protocol is frozen
   for compatibility, and the parameter ids are part of the preset format. A
   two-line issue saves a two-day pull request.

## What a good contribution looks like

- **It is measured.** DSP changes come with the regression test or the
  audition dump that proves them (`tools/regression`, `tools/audition`), and a
  statement of their cost on the device (`nexus-utils/bench-native.sh`). The
  project has shipped a confident comment that was wrong exactly once; the
  rule since is that an audio claim is measured, not reasoned about.
- **It respects the frozen surfaces.** The `ParamId` enum is append-only, the
  `MeterShm` layout and the sushi_rpc-compatible wire protocol do not change
  without a version bump, the engine never logs to the SD card, and the Bela
  engine never includes anything but `render.cpp` from `<Bela.h>`.
- **It builds everywhere it touches.** The desktop host compiles on macOS and
  Windows (CI runs both), the bridge cross-compiles for aarch64, the engine
  builds on the device with `make`.
- **It carries the SPDX line.** New first-party source files start with
  `SPDX-License-Identifier: PolyForm-Shield-1.0.0` (after the shebang if there
  is one). Third-party code keeps its own header and is listed in `NOTICE`.
- **It names what it borrows.** If a contribution adapts someone else's code,
  schematic, font or sample, say so in the pull request with the author and
  the licence. Apache-2.0, MIT, zlib, public domain and the SIL OFL are fine.
  GPL and AGPL code cannot enter this tree.

## Where things are

| Part | Path | Notes |
|---|---|---|
| Engine | `native-preamp/` | header-only DSP under `dsp/`, params in `Params.h` |
| Bridge | `webapp/backend/` | Rust; `cargo test` runs on a PC |
| Web UI | `webapp/frontend/` | in this repository |
| Desktop host | `desktop/` | iPlug2 submodule + patches; see `desktop/README.md` |
| Device scripts | `nexus-utils/` | mirrored to `~/nexus-utils/` on the Bela |
| Hardware | `hardware/` | KiCad, Fusion, faceplate, BOMs |
| Design notes | `docs/superpowers/specs/` | one spec per decision, dated |

`CLAUDE.md` at the root is the project's working-rules file; the constraints in
it (RT rules, meter slot map, deprecated parameters) apply to human
contributors too.

## Pull requests

- One topic per pull request. A refactor and a behaviour change are two.
- Commit messages say what changed and why, in plain words.
- The CI must be green: the Windows desktop build runs on every push that
  touches the host, the bridge or the engine; the macOS build is dispatched by
  the maintainer.
- Reviews are frank. Findings are about the code; a "no" comes with the reason.

## Reporting a security issue

The bridge's password protects a panel on a network you trust; there is no TLS
in the stack by design. If you find a way around the gate, or any way for a
network peer to take over a box, write to the maintainer privately through the
GitHub security advisory form rather than opening a public issue.
