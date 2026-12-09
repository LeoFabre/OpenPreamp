#!/usr/bin/env bash
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
# render-ab.sh — render a listening A/B of the master clip candidates.
#
#   tools/audition/render-ab.sh <audio-file> [driveDb] [hpHz] [foldAmount]
#   tools/audition/render-ab.sh --demo            # built-in drum-ish signal
#
# Defaults: drive +8 dB, foldback highpass 2500 Hz, amount 1.0.
#
# The input path must be INSIDE the repo (it is mounted into the container as
# /work). Copy your file in first if it lives elsewhere; the script does that for
# you when you pass an absolute path outside the tree.
#
# Output: tools/audition/out/{0_dry,1_tanh_old,2_corner,3_hp_foldback}.wav
#   (`2_corner` was `2_adaa_corner` before 2026-07-21 — renders older than that
#    date still carry the old name on disk; the algorithm is the same one.)
# All four are RMS-matched and share one post-gain, so a blind A/B is fair.
set -euo pipefail
export MSYS_NO_PATHCONV=1

REPO="$(cd "$(dirname "$0")/../.."; pwd)"
IN="${1:---demo}"
DRIVE="${2:-8}"
HPHZ="${3:-2500}"
AMT="${4:-1.0}"

cd "$REPO"
mkdir -p tools/audition/out tools/audition/in

# Bring an outside file into the tree so the container can see it.
if [ "$IN" != "--demo" ]; then
    if [ ! -f "$IN" ]; then echo "no such file: $IN" >&2; exit 2; fi
    case "$IN" in
        "$REPO"/*) REL="${IN#$REPO/}" ;;
        tools/*|native-preamp/*|webapp/*) REL="$IN" ;;
        *) cp -f "$IN" "tools/audition/in/$(basename "$IN")"
           REL="tools/audition/in/$(basename "$IN")"
           echo "copied into the tree: $REL" ;;
    esac
else
    REL="--demo"
fi

# Arguments are passed as POSITIONAL PARAMETERS to bash -c, never interpolated into
# the command string. Interpolating them meant a single quote anywhere in a value
# closed the quoting and the rest ran as shell — and the realistic trigger is not an
# attack, it is an apostrophe in a track title, with the repo bind-mounted rw at
# /work. The script body below is single-quoted, so nothing here expands host-side.
docker run --rm -v "${REPO}:/work" -w /work nexus-crossbuild:latest \
    bash -c '
set -e
CXX="clang++ --target=aarch64-linux-gnu --gcc-toolchain=/usr -fuse-ld=lld"
INC="-I native-preamp -I native-preamp/dsp -I native-preamp/dsp/freeverb -I native-preamp/dsp/sampletower -I native-preamp/dsp/dubwize -I native-preamp/dsp/graindr"
$CXX -std=c++17 -O2 -mcpu=cortex-a53 $INC \
    native-preamp/dsp/sampletower/AudioFile.cpp tools/audition/ab_clipper.cpp -o /tmp/ab
qemu-aarch64-static -L /usr/aarch64-linux-gnu /tmp/ab "$1" tools/audition/out "$2" "$3" "$4"
' _ "$REL" "$DRIVE" "$HPHZ" "$AMT"
echo
echo "Files are in tools/audition/out/ — listen 0 -> 1 -> 2 -> 3."
