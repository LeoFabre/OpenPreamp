#!/usr/bin/env bash
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
# alias-probe.sh — build + run alias_probe, then analyse the dumps.
#
#   tools/audition/alias-probe.sh [driveDb ...]     # default: 2 4 6
set -euo pipefail
export MSYS_NO_PATHCONV=1

REPO="$(cd "$(dirname "$0")/../.."; pwd)"
cd "$REPO"
DRIVES=("$@")
[ ${#DRIVES[@]} -eq 0 ] && DRIVES=(2 4 6)

for D in "${DRIVES[@]}"; do
    OUT="tools/audition/probe-${D}dB-b${PROBE_BIN:-3793}"
    mkdir -p "$OUT"
    # Positional parameters, not string interpolation — a single quote in any value
    # would otherwise close the quoting and run the remainder as shell.
    docker run --rm -v "${REPO}:/work" -w /work nexus-crossbuild:latest \
        bash -c '
set -e
CXX="clang++ --target=aarch64-linux-gnu --gcc-toolchain=/usr -fuse-ld=lld"
INC="-I native-preamp -I native-preamp/dsp"
$CXX -std=c++17 -O2 -mcpu=cortex-a53 $INC tools/audition/alias_probe.cpp -o /tmp/aprobe
qemu-aarch64-static -L /usr/aarch64-linux-gnu /tmp/aprobe "$1" "$2" "$3"
' _ "$OUT" "$D" "${PROBE_BIN:-3793}"
done
