#!/usr/bin/env bash
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
# tools/crossbuild/extract-sysroot.sh [user@host] — ONE-TIME (device required).
# Extracts the Bela-specific aarch64 sysroot overlay (the bits that exist only on the device, not in
# Debian arm64 repos) and pulls a versioned tarball. Standard arm64 libs (libc/libstdc++) come from
# the *-arm64-cross packages in the Dockerfile, NOT here.
#
# Contents (paths mirror the device, so -I/-L in bela-flags.mk resolve under $(BELA_SYSROOT)):
#   root/Bela/include (+ include/legacy)          Bela headers (Bela.h etc.)
#   root/Bela/build/pru                           generated PRU headers referenced by the compile
#   root/Bela/build/core/*.o                      the 41 prebuilt Bela core objects (link inputs)
#   root/Bela/libraries/WSServer/build/WSServer.o WebSocket server object (link input)
#   usr/evl                                        libevl + EVL/Xenomai-4 headers
#   usr/local/include/seasocks, usr/local/lib/libseasocks.so*   seasocks
set -euo pipefail
DEV="${1:-root@192.168.1.26}"
export MSYS_NO_PATHCONV=1
SSH="ssh -o BatchMode=yes"
OUT="$(cd "$(dirname "$0")"; pwd)/out"; mkdir -p "$OUT"

# Paths (relative to /) that MUST exist on the device.
PATHS=(
  root/Bela/include
  root/Bela/build/pru
  root/Bela/build/core
  root/Bela/libraries/WSServer/build/WSServer.o
  usr/evl
  usr/local/include/seasocks
)
echo "Checking device paths on $DEV ..."
for p in "${PATHS[@]}"; do
  $SSH "$DEV" "test -e /$p" || { echo "MISSING on device: /$p" >&2; exit 1; }
done
$SSH "$DEV" 'ls /usr/local/lib/libseasocks.so* >/dev/null 2>&1' \
  || { echo "MISSING on device: /usr/local/lib/libseasocks.so*" >&2; exit 1; }

# Version stamp.
BELAVER="$($SSH "$DEV" 'git -C /root/Bela rev-parse --short HEAD 2>/dev/null || echo unknown')"
KVER="$($SSH "$DEV" 'uname -r')"
DATE="$(date +%Y%m%d)"
TARNAME="bela-sysroot-${BELAVER}-${DATE}.tar.zst"

echo "Packing sysroot on device -> /tmp/${TARNAME} ..."
$SSH "$DEV" "cd / && tar --zstd -cf /tmp/${TARNAME} \
  ${PATHS[*]} usr/local/lib/libseasocks.so*"
echo "Pulling tarball ..."
scp -o BatchMode=yes "$DEV:/tmp/${TARNAME}" "$OUT/${TARNAME}"
$SSH "$DEV" "rm -f /tmp/${TARNAME}"

SHA="$(sha256sum "$OUT/${TARNAME}" | cut -d' ' -f1)"
SIZE="$(du -h "$OUT/${TARNAME}" | cut -f1)"
echo
echo "Built $OUT/${TARNAME} ($SIZE)"
echo "  sha256=$SHA"
echo "  belaVer=$BELAVER kernel=$KVER"
echo
echo "Next: gh release create crossbuild-sysroot-${BELAVER} \"$OUT/${TARNAME}\" ..."
echo "      then set SYSROOT_URL / SYSROOT_SHA256 (=$SHA) in tools/crossbuild/sysroot.lock"
