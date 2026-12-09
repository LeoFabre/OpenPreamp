# tools/crossbuild — off-device aarch64 cross-build for native-preamp

Cross-compile the Bela `native-preamp` engine **and** run the host regression tests on the x86_64
dev PC in Docker, so nothing heavy is ever compiled on the 442 MB Bela (which OOM-thrashes at `-O2`).
Reproducible without a device attached — this is the cross-build foundation the CI release pipeline
(shippable-appliance Piece 3) will call.

## Prerequisites

- Docker Desktop running (Linux engine).
- Windows Git Bash: the scripts already `export MSYS_NO_PATHCONV=1`; SSH/scp to the device use
  `-o BatchMode=yes`.
- A device is needed **only** for the one-time bootstrap (sysroot extraction + flag capture) and for
  `build-engine.sh --deploy`. Everyday builds need no device.

## Everyday use

```bash
# 1. Build the cross-build image once (pulls the pinned sysroot from the Release, sha256-verified).
bash tools/crossbuild/build-image.sh

# 2. Run the host regression tests (cross-compiled to aarch64, run under qemu — the REAL NEON path).
bash tools/crossbuild/build-tests.sh run-all
bash tools/crossbuild/build-tests.sh tools/regression/native_fx_loop_test.cpp   # a single test

# 3. Cross-build the engine, and optionally deploy + restart it on the device.
bash tools/crossbuild/build-engine.sh              # -> tools/crossbuild/out/native-preamp (aarch64)
bash tools/crossbuild/build-engine.sh --deploy     # ... + scp to the device + start-native.sh
```

## How it works

- **Toolchain:** `clang-15` (matches the device's clang 15.0.6) used as a cross-compiler via
  `--target=aarch64-linux-gnu --gcc-toolchain=/usr -fuse-ld=lld`. Standard arm64 libc/libstdc++ come
  from Debian's `*-arm64-cross` packages; the Bela-specific bits come from the sysroot overlay.
- **Sysroot (two layers):** Debian arm64 multiarch (standard libs) **+** a device-extracted overlay
  published as a versioned tarball (Bela headers + the **41 prebuilt Bela core objects** + WSServer.o
  + `libevl` + `seasocks` — the engine links these directly; there is no `libbela.so`).
- **Flags:** `bela-flags.mk` holds the exact compile/link flags captured from the on-device build
  (`clang++ -O3 -mcpu=cortex-a53 -ftree-vectorize -ffast-math -std=c++14` + Bela defines; link against
  the core objects + `-lseasocks -levl`). The engine is built at the **same `-O3`** as on-device for
  RT/WCET parity — never `-O0`.
- **Host tests** don't touch Bela core — they compile the header-only DSP + freeverb/sampletower and
  run under `qemu-aarch64-static`, exercising the production NEON path off-device.

## Reproducibility

`sysroot.lock` pins everything that enters the image: the base-image digest, the sysroot Release
tag/asset + sha256, and the reference Bela/kernel/clang versions. `build-image.sh` (remote mode) rebuilds the
image byte-for-byte from those pins with **no device attached**; a sha256 mismatch on the tarball
fails the build.

## The one device-dependent operation

When the device's **Bela image / kernel / EVL** changes, re-bootstrap (this is the only step that
needs a device):

```bash
# 1. Re-extract the sysroot overlay and publish it.
bash tools/crossbuild/extract-sysroot.sh root@bela.local
gh release create crossbuild-sysroot-<belaVer> tools/crossbuild/out/bela-sysroot-*.tar.zst ...
#    -> update SYSROOT_TAG / SYSROOT_ASSET / SYSROOT_SHA256 / BELA_VERSION / DEVICE_KERNEL in sysroot.lock

# 2. If the Bela *build* changed (compiler/flags/objects), re-capture the flags:
#    on device: `cd /root/Bela && touch projects/native-preamp/render.cpp && make PROJECT=native-preamp -n`
#    (compile line) and a forced `AT=` relink (link line) -> update bela-flags.mk.
```

## CI (`.github/workflows/crossbuild.yml`)

A GitHub Actions workflow runs these scripts on `ubuntu-latest` (no device): build image → host gate
(`build-tests.sh run-all`) → cross-build engine → upload artifact. It publishes to **two channels a
maker can choose between**:

- **edge** — a rolling pre-release (tag `edge`) tracking the latest `master`: refreshed on every push
  to `master`, a daily cron, and on demand (`workflow_dispatch` — run the workflow from the Actions
  tab or `gh workflow run crossbuild.yml`). Bleeding edge.
- **stable** — a normal Release cut from a semver tag `v*`.

The engine binary is attached as `native-preamp-aarch64` to each. **Device-side channel *selection*
(an edge/stable toggle the operator picks) is the update mechanism's job (Piece 2) — not yet
built; CI's role here is to *produce* both channels.** When `make-swu.sh` lands (Piece 2), a
follow-up adds a `.swu` pack/sign step publishing the signed `.swu` to each channel.

## Scope boundary

This directory is the reproducible cross-build **tooling**; the CI above calls it. See
`docs/superpowers/specs/2026-07-18-reproducible-crossbuild-foundation-design.md` and
`2026-07-18-crossbuild-ci-workflow-design.md`.

## Known notes

- `run-all` is fully green. Four host tests that had rotted against engine API/law/param-enum
  changes were repaired (2026-07-18): `native_sends_test` (current send law, cap 0 dB),
  `native_strip_parity` (`defaultNorm()` function vs the old `kDefaultNorm[]` table),
  `native_param_test` (`SUBROAR_DRIVE` vs removed `ROAR_LP_SAT_DRIVE`), and `native_snapshot_test`
  (rewritten ordinal-agnostic — references `ParamId` symbols + relational wire-format invariants so
  it no longer rots when params are added/removed).
- `native_fx_capture.cpp` is a manual capture/analysis tool (needs CLI args:
  `<dry|delay|reverb> <out.f32>`), not a pass/fail gate — it's skiplisted out of `run-all`; run it by
  hand: `build-tests.sh tools/regression/native_fx_capture.cpp`.
- Third-party licenses (all permit binary redistribution): Bela LGPL-3.0, libevl MIT, seasocks BSD-2.
  Attributions are in the sysroot Release notes.
