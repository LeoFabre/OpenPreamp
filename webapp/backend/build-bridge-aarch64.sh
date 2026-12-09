#!/usr/bin/env bash
# Cross-build nexus-bridge for the Bela (aarch64) in a rust:1 container, then
# EXTRACT the artifact out of the build-cache volume onto the host target/ dir.
#
# WHY THE EXTRACT STEP: the build mounts a named Docker volume
# (bridge-build-cache) OVER target/ for fast incremental compiles. That means
# the fresh binary lands INSIDE the volume, NOT at the host path. Deploy scripts
# (deploy-webapp.sh) read the host path — so without copying the artifact out,
# they ship whatever stale binary was last on the host fs. This cost hours on
# 2026-06-17 (device served raw values from a months-stale binary). Always run
# this script (or extract from the volume) — never trust the host target/ dir
# after a volume-mounted build.
#
# Run this on the host that has Docker + the repo (the VPS). The repo must be
# present (rsync'd) at the path this script lives under.
#
# Env overrides:
#   CACHE_REGISTRY=nexus-bridge-cargo-cache   cargo registry cache volume
#   CACHE_TARGET=bridge-build-cache           target/ incremental cache volume
#   RUST_IMAGE=rust:1                         builder image
set -euo pipefail
export MSYS_NO_PATHCONV=1

REPO_ROOT="$(cd "$(dirname "$0")/../.." && pwd)"   # webapp/backend -> repo root
CACHE_REGISTRY="${CACHE_REGISTRY:-nexus-bridge-cargo-cache}"
CACHE_TARGET="${CACHE_TARGET:-bridge-build-cache}"
RUST_IMAGE="${RUST_IMAGE:-rust:1}"
TRIPLE="aarch64-unknown-linux-gnu"
OUT_DIR="${REPO_ROOT}/webapp/backend/target/${TRIPLE}/release"
mkdir -p "${OUT_DIR}"

echo "repo root : ${REPO_ROOT}"
echo "out dir   : ${OUT_DIR}"

# Repo-root mount so build.rs can read ../../native-preamp/Params.h (engine-id
# codegen). The target/ volume holds incremental state; /out is a SEPARATE host
# bind we copy the final artifact into so the host fs gets the fresh binary.
docker run --rm \
  -v "${REPO_ROOT}":/work -w /work/webapp/backend \
  -v "${CACHE_REGISTRY}":/usr/local/cargo/registry \
  -v "${CACHE_TARGET}":/work/webapp/backend/target \
  -v "${OUT_DIR}":/out \
  "${RUST_IMAGE}" bash -c '
    set -e
    # arm64 multiarch so the aarch64 alsa-sys link (story 6.1) finds libasound.
    # Native libasound2-dev too, for the host cargo-test step below.
    dpkg --add-architecture arm64
    apt-get update -qq
    apt-get install -y -qq gcc-aarch64-linux-gnu libasound2-dev libasound2-dev:arm64 >/dev/null 2>&1
    rustup target add aarch64-unknown-linux-gnu >/dev/null 2>&1
    echo "=== test (host) ==="
    # No PKG_CONFIG cross env here: the host test links native (amd64) libasound
    # via pkg-config default search. Scoping the cross vars to the cross build only
    # keeps this step honest.
    # `|| true` keeps the grep filter from aborting under `set -e`, but the test
    # exit code is preserved via PIPESTATUS and GATES the build — a red test must
    # not ship an artifact.
    cargo test --release 2>&1 | grep -E "test result|FAILED|error\[|error:" || true
    tc=${PIPESTATUS[0]}
    if [ "$tc" -ne 0 ]; then echo "HOST TESTS FAILED (cargo exit $tc) — aborting before cross-build"; exit 1; fi
    echo "=== cross-build aarch64 ==="
    # pkg-config refuses cross by default; point it at the arm64 alsa.pc + sysroot.
    PKG_CONFIG_ALLOW_CROSS=1 \
    PKG_CONFIG_PATH=/usr/lib/aarch64-linux-gnu/pkgconfig \
    PKG_CONFIG_SYSROOT_DIR=/ \
    cargo build --release --target aarch64-unknown-linux-gnu
    echo "=== extract artifact from volume -> host /out ==="
    cp -f "target/aarch64-unknown-linux-gnu/release/nexus-bridge" /out/nexus-bridge
    md5sum /out/nexus-bridge target/aarch64-unknown-linux-gnu/release/nexus-bridge
  '

echo "fresh aarch64 binary at: ${OUT_DIR}/nexus-bridge"
md5sum "${OUT_DIR}/nexus-bridge"
