#!/usr/bin/env bash
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
# tools/crossbuild/build-engine.sh [--deploy [user@host]]  — cross-compile the aarch64 native-preamp
# engine off-device (clang-15 + Bela's captured flags + prebuilt core objects) and, with --deploy,
# scp it to the device and restart. The repo is the source of truth; the engine is never built
# on-device again.
set -euo pipefail
export MSYS_NO_PATHCONV=1   # keep Docker's /work + volume paths intact on Windows Git Bash
REPO="$(cd "$(dirname "$0")/../.."; pwd)"
DEPLOY=0; DEV="root@192.168.1.26"
if [ "${1:-}" = --deploy ]; then DEPLOY=1; [ -n "${2:-}" ] && DEV="$2"; fi

echo "Cross-compiling native-preamp ..."
docker run --rm -v "${REPO}:/work" -w /work nexus-crossbuild:latest \
  make -f tools/crossbuild/engine.mk engine

OUT="${REPO}/tools/crossbuild/out/native-preamp"
# Note: [ -f ] not [ -x ] — the Windows bind-mount doesn't preserve the execute bit; the device
# scp target gets its perms set below anyway.
[ -f "$OUT" ] || { echo "build produced no binary at $OUT" >&2; exit 1; }
echo "Built $OUT"

if [ "$DEPLOY" = 1 ]; then
  echo "Deploying to $DEV ..."
  scp -o BatchMode=yes "$OUT" "${DEV}:/root/Bela/projects/native-preamp/native-preamp"
  ssh -o BatchMode=yes "$DEV" 'chmod +x /root/Bela/projects/native-preamp/native-preamp; bash ~/nexus-utils/start-native.sh'
fi
