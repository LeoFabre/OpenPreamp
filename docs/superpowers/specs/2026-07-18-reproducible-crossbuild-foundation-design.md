# Reproducible cross-build foundation (Docker) — design

**Date:** 2026-07-18
**Status:** approved (brainstorming)
**Related:** CLAUDE.md TODO "Shippable appliance — Piece 3: reproducible flashable image + CI release"
(this is the *cross-build foundation* that Piece 3's CI will call). Memories
`no-heavy-host-compile-on-bela`, `never-scp-test-into-bela-project-dir`.

## Problem

Today both on-device build paths are slow and fragile on the 442 MB Bela (Gem Multi / PocketBeagle2,
aarch64):

- The **native engine** (`native-preamp`) is built on-device with `make -C /root/Bela
  PROJECT=native-preamp` (~90–120 s, single TU).
- The **host regression tests** (`tools/regression/native_*.cpp`) are compiled on-device. At `-O2`
  the full-engine translation unit OOM-thrashes the box (sshd banner timeout; `cc1plus` OOM-killed;
  ~25 min recovery once). Putting a test `.cpp` in the Bela project dir also once broke the engine
  binary (the Bela Makefile links *every* `.cpp` in that dir).

We want to move all compilation **off-device onto the dev PC (Windows + Docker)**, reproducibly, so
that: engine builds are fast and never touch device RAM; host tests run off-device with zero OOM
risk; and the same tooling becomes the reproducible foundation the Piece-3 CI release pipeline calls.

## Goals / non-goals

**Goals**
- Cross-compile the aarch64 `native-preamp` engine binary on the x86_64 dev PC in Docker; `scp` the
  binary to the device (no more on-device engine builds).
- Cross-compile the `native_*` host tests and run them under QEMU user-mode emulation (the **real
  NEON path**, since the DSP is NEON-optimised in prod), off-device, no OOM risk.
- Be **reproducible without a device attached**: pinned base image, pinned toolchain, pinned sysroot
  artifact — so CI (Piece 3) can build the same image and call the same scripts.

**Non-goals (explicit scope boundary)**
- The hosted **CI runner wiring** itself (GitHub Actions workflow that builds the image, runs tests,
  cross-builds the engine, then packs+signs the `.swu`) is a **follow-up spec** (Piece 3 CI proper).
  This spec delivers the tooling that workflow will call; the scripts are non-interactive with clean
  exit codes so they run identically locally and in CI.
- No change to the engine/bridge/webapp source, the RT model, or the wire protocol.
- No attempt to reproduce Bela's full Makefile logic (see Approach, below).

## Revision 2026-07-18 (post-capture) — real Bela build facts

Capturing the on-device build (`make -n` + forced `AT=` relink) corrected several assumptions. The
design below stands; these are the concrete values that replace the earlier guesses:

- **Toolchain is clang, not g++.** Device uses `clang++` **15.0.6** (Debian). The cross-build image
  uses **clang-15** with `--target=aarch64-linux-gnu` + `lld` (clang is a native cross-compiler;
  matches the device's codegen). No `g++-*-aarch64` toolchain.
- **No `libbela.so`.** The engine statically links **41 prebuilt Bela core objects**
  (`/root/Bela/build/core/*.o`, incl. `default_main.o` which provides `main()`) **+**
  `libraries/WSServer/build/WSServer.o`. These become link-input blobs in the extracted sysroot
  (re-extracted only when Bela core changes). ABI note: they're clang-15/aarch64 objects; the image
  pins clang-15 to match, and the soak (Task 5) validates the link.
- **Real runtime deps** (from `ldd`): **`libseasocks` + `libevl`** only (+ standard libc/libstdc++/
  pthread/rt). NOT libbela/NE10/prussdrv/asound. So the extracted overlay = Bela includes
  (`/root/Bela/{include,include/legacy,build/pru}`), `/usr/evl` (headers + `libevl.so.6`), seasocks
  (`/usr/local/include/seasocks` + `/usr/local/lib/libseasocks.so*`), and the 41 core `.o` + WSServer.o.
- **Exact compile flags** (frozen in `bela-flags.mk`): `-O3 -g -mcpu=cortex-a53 -mtune=cortex-a53
  -ftree-vectorize -ffast-math -std=c++14 -DNDEBUG -DBELA_USE_POLL -DENABLE_PRU_UIO=0
  -DENABLE_PRU_RPROC=1 -DIS_AM62_PB2 -DIS_AM62 -DBELA_HAS_GPIO -DBELA_HAS_PRU_AND_MCASP
  "-DBELA_RT_WRAP(call)=call" -DBELA_EVL` + firmware-path defines + the `-I` include set.
- **Exact link**: `clang++ -Llib/ -Wl,--as-needed -no-pie -pthread -o native-preamp <core *.o>
  WSServer.o <our *.o> -lseasocks -L/usr/evl/lib/aarch64-linux-gnu -levl -lpthread -lrt`.
- **Host tests are unaffected**: they never touch Bela core — clang `--target=aarch64` compiles the
  DSP + freeverb/sampletower and QEMU runs them.

## Chosen approach (Approach 1)

Own **minimal cross-build image + scripts** with the Bela compile/link flags **captured and pinned**
to a Bela version, rather than cross-invoking Bela's device-specific Makefile (fragile: it runs
`xeno-config` detection, sclang steps, etc.) or relying on Bela's official cross toolchain (uncertain
support for this 2026 EVL / Xenomai-4 / Dovetail image).

Rejected: **Approach 2** (copy the whole Bela tree, cross-invoke `make`) — fragile device-specific
config steps. **Approach 3** (official Bela cross toolchain) — version-mismatch risk on the new EVL
image.

## Architecture

All tooling lives under `tools/crossbuild/`:

```
tools/crossbuild/
  Dockerfile            # Debian x86 base + aarch64 toolchain + qemu-user + sysroot
  extract-sysroot.sh    # one-shot (device required): rsync Bela-specific bits -> published tarball
  build-engine.sh       # cross-compile native-preamp -> aarch64 binary (+ --deploy scp)
  build-tests.sh        # cross-compile native_*.cpp + run under qemu-aarch64 (real NEON path)
  bela-flags.mk         # captured compile/link flags (mcpu=cortex-a53, -levl, libbela...), pinned
  sysroot.lock          # pins: tarball URL+sha256, Bela version, base-image digest, apt versions
  README.md             # setup, reproducibility, versions, the one device-dependent op
```

### Component: sysroot (versioned artifact)

The sysroot is **two layers**:

1. **Debian arm64 multiarch base** — standard libs pulled reproducibly from Debian inside the image:
   `dpkg --add-architecture arm64` then `apt install …:arm64` for libc/libstdc++-12/libasound2-dev
   (and any other standard `-dev` the link needs). No device involved.
2. **Bela-specific overlay** — the bits that exist **only** on the device (not in Debian repos),
   extracted once by `extract-sysroot.sh` and published as a versioned tarball:
   - `libbela.so` / `libbelaextra.so` + Bela headers (`Bela.h` + core) from `/root/Bela/{lib,include}`
   - `/usr/evl/` (libevl + EVL/Xenomai-4 headers)
   - `libseasocks`, `libNE10`, `libprussdrv` (+ any headers the link needs)

`extract-sysroot.sh` rsyncs those paths over ssh into a staging dir, tars to
`bela-sysroot-<belaVer>-<date>.tar.zst`, computes `sha256`, and publishes the tarball as a **GitHub
Release asset** (too large to commit). It writes the URL + sha256 into `sysroot.lock`.

**`sysroot.lock` pins everything that enters the image** (this is what makes the build reproducible
without a device):
- `debian:bookworm-slim@sha256:…` base digest
- exact apt package versions for the toolchain + arm64 libs (via `snapshot.debian.org` for
  reproducible apt, or explicitly pinned versions)
- sysroot tarball URL + sha256
- reference Bela version + device kernel/EVL version

### Component: cross-build image (`Dockerfile`)

- `FROM debian:bookworm-slim@<pinned digest>` (x86_64).
- apt (pinned): `g++-12-aarch64-linux-gnu` (matches the device's gcc 12.2 for closest codegen),
  `qemu-user-static` + binfmt, `zstd`, `rsync`, `openssh-client` (for `--deploy`), `make`.
- `dpkg --add-architecture arm64` + pinned arm64 `-dev` libs (layer 1 of the sysroot).
- `ADD` the pinned sysroot tarball (sha256-verified) to `/opt/bela-sysroot` (layer 2).
- Consumes `sysroot.lock`. Reconstructible byte-for-byte without a device.

### Component: `build-engine.sh`

- Compiles the engine TU `render.cpp` (pulls in all header-only DSP) + `dsp/freeverb/*.cpp` +
  `dsp/sampletower/AudioFile.cpp` with
  `aarch64-linux-gnu-g++-12 --sysroot=/opt/bela-sysroot -mcpu=cortex-a53 -mtune=cortex-a53`
  plus the flags from `bela-flags.mk`, linking
  `-levl -lbela -lseasocks -lNE10 -lasound -lpthread -lrt -no-pie` → aarch64 `native-preamp`.
- **Optimisation matches the on-device build, NOT `-O0`.** The engine is RT audio: it must be
  compiled at the same optimisation level Bela uses on-device (typically `-O3`; captured from
  `make V=1`, see below) so the cross-built binary keeps the validated NEON vectorisation and WCET
  headroom (363 µs budget at `-p16`). The `-O0` caution from the memories was *only* about on-device
  host-test compiles under RAM pressure — it does not apply here (we build on the PC).
- **The exact compile flags (incl. the `-O` level) and link line** (lib order + the Xenomai/EVL-
  generated LDFLAGS) are captured **once** via `make PROJECT=native-preamp V=1` on the device,
  frozen into `bela-flags.mk`, and pinned to the Bela version in `sysroot.lock`. Parity is then
  confirmed by the soak criterion below.
- `--deploy` (optional): `scp` the binary to the device + `~/nexus-utils/start-native.sh`. The repo
  source is the source of truth; the engine is never built on-device again.

### Component: `build-tests.sh`

- Cross-compiles a given `tools/regression/native_*.cpp` (no libbela — the host tests use only the
  DSP) with the same toolchain at `-O2` (no RAM constraint on the PC), linking freeverb + sampletower.
- Runs it under `qemu-aarch64 -L /opt/bela-sysroot ./test` → **real NEON path**, off-device, returns
  the test's exit code. A `run-all` mode loops over `tools/regression/native_*.cpp`.

## Data flow

```
[one-time]  device --(rsync)--> extract-sysroot.sh --> bela-sysroot-*.tar.zst (+sha256)
                                                     --> GitHub Release asset + sysroot.lock

[image]     sysroot.lock + Dockerfile --> docker build --> crossbuild image (pinned, no device)

[engine]    render.cpp + dsp/*  --build-engine.sh(in image)--> aarch64 native-preamp
                                                            --[--deploy]--> scp device + start-native.sh

[tests]     native_*.cpp + dsp/* --build-tests.sh(in image)--> aarch64 test --qemu-aarch64--> exit code
```

## Error handling

- `extract-sysroot.sh`: fails hard if any required path is missing on the device (lists what's
  missing); never publishes a partial tarball.
- `Dockerfile`: sha256 mismatch on the sysroot tarball → build fails (tamper/staleness guard).
- `build-engine.sh` / `build-tests.sh`: propagate compiler/linker non-zero exit; `--deploy` only runs
  if the build succeeded; `scp`/ssh failures are surfaced, not swallowed.
- Missing/again-stale device image after a Bela update → re-run `extract-sysroot.sh` + bump
  `sysroot.lock` (the README documents this as the **only** device-dependent operation).

## Testing / validation

- **Engine parity:** cross-built `native-preamp` deployed via `--deploy` must soak at `-p16` with
  steady-state 0 underruns (same criterion as on-device builds), confirming the cross-toolchain +
  sysroot produce a working RT binary.
- **Host gate:** `build-tests.sh run-all` must reproduce the known-good results
  (`native_graph_sanity` PASS, `native_fx_loop_test` ALL PASS) under QEMU — proving the NEON path
  compiles and behaves.
- **Reproducibility:** rebuilding the image from a clean checkout (no device) with the same
  `sysroot.lock` must succeed and produce a functionally identical engine binary.

## Open implementation details (resolved during implementation, not blockers)

- Exact contents of the Bela header/lib set to extract (captured from `make V=1` + `ldd` on the
  device engine binary).
- Whether `snapshot.debian.org` pinning or explicit apt version pins is simpler for the arm64 libs.
- Windows/Docker path handling for the repo bind-mount (use the scratchpad-style absolute paths;
  `MSYS_NO_PATHCONV=1` conventions already used in this repo).
