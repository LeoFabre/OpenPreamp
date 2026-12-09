#!/usr/bin/env bash
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
# tools/crossbuild/build-image.sh [--local]  — build the nexus-crossbuild:latest cross-build image.
#   (default)  reproducible: download the PINNED sysroot Release asset (authenticated via gh, so it
#              works for the private repo / CI GITHUB_TOKEN), sha256-verify it, then build. No device.
#   --local    validation: use the freshly-extracted tarball in out/ (before publishing a release).
# Either way the Dockerfile just COPYs the tarball — no token is baked into the image.
set -euo pipefail
cd "$(dirname "$0")"
set -a; . ./sysroot.lock 2>/dev/null || true; set +a

if [ "${1:-}" = --local ]; then
  TARBALL="$(ls -1 out/bela-sysroot-*.tar.zst 2>/dev/null | head -1)"
  [ -n "$TARBALL" ] || { echo "No out/bela-sysroot-*.tar.zst — run extract-sysroot.sh first" >&2; exit 1; }
  echo "Building image (LOCAL sysroot: $TARBALL)"
else
  : "${SYSROOT_TAG:?set SYSROOT_TAG in sysroot.lock (publish the release first)}"
  : "${SYSROOT_ASSET:?set SYSROOT_ASSET in sysroot.lock}"
  : "${SYSROOT_SHA256:?set SYSROOT_SHA256 in sysroot.lock}"
  mkdir -p out
  echo "Downloading pinned sysroot asset $SYSROOT_ASSET (tag $SYSROOT_TAG) via gh ..."
  gh release download "$SYSROOT_TAG" --pattern "$SYSROOT_ASSET" --dir out --clobber
  echo "${SYSROOT_SHA256}  out/${SYSROOT_ASSET}" | sha256sum -c -
  TARBALL="out/${SYSROOT_ASSET}"
fi

docker build \
  --build-arg BASE_IMAGE="${BASE_IMAGE:-debian:bookworm-slim}" \
  --build-arg SYSROOT_LOCAL="$TARBALL" \
  -t nexus-crossbuild:latest .
