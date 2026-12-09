# Cross-build CI workflow (Piece 3 CI) — design

**Date:** 2026-07-18
**Status:** approved (brainstorming)
**Builds on:** `2026-07-18-reproducible-crossbuild-foundation-design.md` (the cross-build tooling this
workflow calls). Advances the shippable-appliance Piece 3 CI item.

## Problem

The `tools/crossbuild/` foundation runs locally. We want a GitHub Actions workflow that runs the same
scripts on every change: gate the host tests, cross-build the engine, and publish the aarch64 binary —
reproducibly, on a GitHub-hosted runner, with no device.

## Goals / non-goals

**Goals**
- A green, meaningful CI gate: `build-tests.sh run-all` must pass. This requires fixing the two
  pre-existing stale tests first (they reference removed/renamed engine APIs).
- On PR + push to master: build the image, run the gate, cross-build the engine, upload the aarch64
  binary as a workflow artifact.
- **Two release channels a maker can choose between:**
  - **edge** — rolling pre-release (tag `edge`), refreshed on every push to `master` and by a
    daily schedule (catches sysroot/toolchain drift). Bleeding edge.
  - **stable** — a normal Release cut from a semver tag `v*`.
  The engine binary is attached as `native-preamp-aarch64` to each channel's release. Device-side
  channel *selection* (the operator picking edge vs stable) belongs to the update mechanism
  (Piece 2) and is out of scope here — CI's job is to *produce* both channels.

**Non-goals**
- No deploy/soak (no device on a GitHub-hosted runner). `--deploy` stays a local step.
- No `.swu` packaging — `make-swu.sh` doesn't exist yet (blocked on Piece 2). Deferred.
- No self-hosted runner. GitHub-hosted `ubuntu-latest` (x86_64, Docker) is sufficient: our clang
  cross-compile + qemu-user run there.

## Part A — fix the stale host tests (prerequisite)

_(The gate surfaced **four** rotted tests, not two: the first run masked `native_param_test` and
`native_snapshot_test` behind include errors. All four are fixed below.)_

- `tools/regression/native_sends_test.cpp` — currently asserts the removed **+12 dB boost** send law
  (`norm 5/6 → 0 dB`, `norm 1.0 → +12 dB`). Realign to the shipped law `send_gain::normToLin`
  (`db = -60 + norm*60`; **norm 1.0 → 0 dB / linear 1.0**, capped at 0 dB, hard mute at 0). Update the
  reference points and the mute/restore RMS sub-assertions to the current behaviour.
- `tools/regression/native_strip_parity.cpp` — replace the array access
  `K::kDefaultNorm[(size_t)P::X]` with the function call `InputCore::defaultNorm(P::X)` (the API was
  refactored from a table to a `static constexpr float defaultNorm(ParamId)` function).
- `tools/regression/native_param_test.cpp` — `ROAR_LP_SAT_DRIVE` was renamed → use `SUBROAR_DRIVE`.
- `tools/regression/native_snapshot_test.cpp` — the param enum drifted (239→279 ids). Rewrite it
  **ordinal-agnostic**: reference `ParamId` symbols (Moses bands, sends, `MASTER_EQ_B0..B12`) and
  relational wire-format invariants (`kSnapshotBytes == kParamCount*6`, last id `== kParamCount-1`)
  instead of hardcoded ordinals, so it stops rotting on every param change. (Also: the dry-send
  default is now norm 1.0 / 0 dB unity, not 0.8333.)
- Success: `bash tools/crossbuild/build-tests.sh run-all` exits 0 (all `native_*` green).

## Part B — the workflow (`.github/workflows/crossbuild.yml`)

- **Triggers:** `pull_request`; `push` to `master` filtered to paths `native-preamp/**`,
  `tools/crossbuild/**`, `tools/regression/**`, `.github/workflows/crossbuild.yml`; `push` tags `v*`;
  `workflow_dispatch`; daily `schedule`. `concurrency: { group: crossbuild-${{ github.ref }},
  cancel-in-progress: ${{ github.event_name == 'pull_request' }} }` (cancel only PR runs, never a
  publish).
- **Permissions:** `contents: write` (needed only for the tag→Release step; read covers the rest,
  incl. `gh release download` of the private sysroot asset via the default `GITHUB_TOKEN`).
- **Single job `build` on `ubuntu-latest`:**
  1. `actions/checkout`.
  2. `bash tools/crossbuild/build-image.sh` — env `GH_TOKEN: ${{ github.token }}` so `gh release
     download` can fetch the pinned sysroot asset from this private repo; sha256-verified.
  3. `bash tools/crossbuild/build-tests.sh run-all` — the gate; a non-zero exit fails the job.
  4. `bash tools/crossbuild/build-engine.sh` (no `--deploy`) → `tools/crossbuild/out/native-preamp`.
  5. `actions/upload-artifact` the binary (name `native-preamp-aarch64`).
  6. If `startsWith(github.ref, 'refs/tags/v')`: attach the binary to the Release
     (`gh release upload "$GITHUB_REF_NAME" tools/crossbuild/out/native-preamp` — `gh` is preinstalled).

## Data flow

```
PR / push(master, paths) / tag v* / manual
   -> checkout
   -> build-image.sh   (gh download sysroot asset + sha256 verify -> docker build)
   -> build-tests.sh run-all   [GATE: must pass]
   -> build-engine.sh          -> out/native-preamp (aarch64 ELF)
   -> upload-artifact
   -> (push master / schedule) publish edge channel (rolling `edge` pre-release)
   -> (tag v*)                 publish stable channel (`v*` Release)
```

## Error handling / edge cases

- Scripts use `set -euo pipefail`; any failing step fails the job (no silent green).
- `build-image.sh` remote mode fails hard on a sysroot sha256 mismatch (staleness/tamper guard).
- If `sysroot.lock` points at a Bela version whose Release asset was removed, `gh release download`
  fails the job with a clear error — the fix is to re-bootstrap (documented in the crossbuild README).
- The Docker build + apt install + qemu runs add a few minutes per run; acceptable. (Layer caching is
  a possible later optimization, out of scope here.)

## Testing / validation

- Locally: `bash tools/crossbuild/build-tests.sh run-all` exits 0 after the Part-A fixes.
- CI: the workflow is validated by `workflow_dispatch` on the branch (or the opening PR) — the gate
  runs, the engine cross-builds, and the artifact appears. A red gate on an intentionally-broken test
  confirms the gate actually blocks.

## Scope boundary

When `make-swu.sh` lands (Piece 2), a follow-up adds a `.swu` pack/sign step + publishes the signed
`.swu` to the Release. Not in this spec.
