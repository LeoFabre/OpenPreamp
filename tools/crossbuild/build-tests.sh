#!/usr/bin/env bash
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
# tools/crossbuild/build-tests.sh [test.cpp | run-all]  — cross-compile native_* host tests to
# aarch64 (clang-15 --target) and run them under qemu-aarch64 (the real NEON path), off-device.
# Host tests use only the header-only DSP + freeverb/sampletower — no Bela core, no libbela.
set -euo pipefail
export MSYS_NO_PATHCONV=1   # keep Docker's /work and volume paths intact on Windows Git Bash
REPO="$(cd "$(dirname "$0")/../.."; pwd)"
TARGET="${1:-run-all}"

# Runs inside the container against /work == repo root.
read -r -d '' INNER <<'EOF' || true
set -e
CXX="clang++ --target=aarch64-linux-gnu --gcc-toolchain=/usr -fuse-ld=lld"
INC="-I native-preamp -I native-preamp/dsp -I native-preamp/dsp/freeverb -I native-preamp/dsp/sampletower \
     -I native-preamp/dsp/dubwize -I native-preamp/dsp/graindr"
SRC="native-preamp/dsp/freeverb/revmodel.cpp native-preamp/dsp/freeverb/comb.cpp \
     native-preamp/dsp/freeverb/allpass.cpp native-preamp/dsp/sampletower/AudioFile.cpp"
build_run() {
  local t="$1" base; base="$(basename "$t" .cpp)"
  echo "=== $t ==="
  $CXX -std=c++17 -O2 -mcpu=cortex-a53 $INC $SRC "$t" -o "/tmp/$base"
  qemu-aarch64-static -L /usr/aarch64-linux-gnu "/tmp/$base"
}
if [ "$TARGET" = run-all ]; then
  rc=0
  # Manual capture/analysis tools (need CLI args; not self-contained pass/fail gates) are
  # excluded — run them by hand, e.g. build-tests.sh tools/regression/native_fx_capture.cpp.
  # native_fx_isolate was documented as excluded in tools/README.md but was NOT in
  # this list, so run-all executed it as if it were a pass/fail gate. Aligned with
  # the README by the story-1.3 code review (2026-07-19).
  SKIP="native_fx_capture native_fx_isolate"

  # native_control_server_test HANGS FOREVER under qemu-aarch64, and it sorts FIRST, so leaving it in
  # this loop blocks the whole gate rather than failing it (found 2026-07-29 — run-all had been
  # unrunnable since the test landed on 2026-07-28). It is not a product bug: the same source is ALL
  # PASS natively on x86-64 Linux (stop() returns in 0 ms) and ALL PASS on Windows, so real aarch64
  # Linux — the Bela — is not implicated. It is qemu-user's socket/thread emulation not reproducing
  # close()-unblocks-accept(). tools/regression/win-tests/CMakeLists.txt already documented that this
  # crossbuild "cannot exercise" the ControlServer loopback; that exclusion was simply never wired
  # here. Run it on a desktop OS instead — that is what win-tests exists for.
  QEMU_SKIP="native_control_server_test"

  for t in tools/regression/native_*.cpp; do
    b="$(basename "$t" .cpp)"
    case " $SKIP " in *" $b "*) echo "=== $t (skipped: manual capture tool) ==="; continue;; esac
    case " $QEMU_SKIP " in
      *" $b "*) echo "=== $t (skipped: hangs under qemu — run via tools/regression/win-tests) ==="; continue;;
    esac
    build_run "$t" || rc=1
  done
  exit $rc
else
  build_run "$TARGET"
fi
EOF

docker run --rm -v "${REPO}:/work" -w /work -e TARGET="$TARGET" nexus-crossbuild:latest \
  bash -c "$INNER"
