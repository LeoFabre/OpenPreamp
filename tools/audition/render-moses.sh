#!/usr/bin/env bash
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
# render-moses.sh — MANUAL AUDITION TOOL, not a gate. Listening A/B of the 2026-11-17 Moses change
# (1f465c2: 10 ms MOSES_BYPASS crossfade + subroar run through Moses' allpass rotation), through the
# REAL engine (InputCore) of two commits, offline, on a synthetic 16 s dub loop.
#
#   tools/audition/render-moses.sh [OLD_REV] [NEW_REV]      # defaults: f2bbd35 HEAD
#
# Each engine is exported with `git archive` (committed sources only: the working tree's uncommitted
# edits are never compiled in) into a scratch dir, next to a symlink to the siren submodule (the
# engine includes it by relative path), and tools/audition/ab_moses.cpp is built against each.
# Output: tools/audition/out-moses/{source,bypass_*,bypass_comp_*,subroar_*,subroar0db_*,
# ref_direct,ref_subroar_bypass}.wav (24-bit stereo, 44.1 kHz), plus .flac when an encoder exists.
# One common post-gain per group (hottest peaks at -1 dBFS), never per-file loudness matching.
set -euo pipefail
REPO="$(cd "$(dirname "$0")/../.."; pwd)"
OLD_REV="${1:-f2bbd35}"
NEW_REV="${2:-HEAD}"
SCRATCH="${AB_MOSES_SCRATCH:-$(mktemp -d)}"
OUT="$REPO/tools/audition/out-moses"
CXX="${CXX:-c++}"
mkdir -p "$SCRATCH/raw" "$OUT"
# The engine publishes meters to POSIX shm: keep it off any real segment on this machine.
export NEXUS_METERS_NAME="/ab-moses-$$"

build() {   # build <tag> <rev>
    local tag="$1" rev="$2" tree="$SCRATCH/$1"
    rm -rf "$tree"; mkdir -p "$tree/third_party"
    git -C "$REPO" archive "$rev" native-preamp | tar -x -C "$tree"
    ln -s "$REPO/third_party/dubplex-siren-core" "$tree/third_party/dubplex-siren-core"
    local np="$tree/native-preamp"
    "$CXX" -std=c++17 -O2 -I "$np" -I "$np/dsp/freeverb" -I "$np/dsp/sampletower" \
        "$np/dsp/freeverb/revmodel.cpp" "$np/dsp/freeverb/comb.cpp" "$np/dsp/freeverb/allpass.cpp" \
        "$np/dsp/sampletower/AudioFile.cpp" "$REPO/tools/audition/ab_moses.cpp" -o "$SCRATCH/ab_moses_$tag"
    echo "built $tag = $(git -C "$REPO" rev-parse --short "$rev")"
}
build old "$OLD_REV"
build new "$NEW_REV"
"$SCRATCH/ab_moses_old" render old "$SCRATCH/raw"
"$SCRATCH/ab_moses_new" render new "$SCRATCH/raw"
"$SCRATCH/ab_moses_new" finish "$SCRATCH/raw" "$OUT"
rm -f "/dev/shm/ab-moses-$$"

if command -v flac >/dev/null; then
    for w in "$OUT"/*.wav; do flac -s -f -8 "$w" -o "${w%.wav}.flac"; done
elif command -v ffmpeg >/dev/null; then
    for w in "$OUT"/*.wav; do ffmpeg -loglevel error -y -i "$w" -compression_level 8 "${w%.wav}.flac"; done
else
    echo "(no flac/ffmpeg on this machine: WAV only)"
fi
echo
echo "Files are in $OUT/"
ls -l "$OUT"
