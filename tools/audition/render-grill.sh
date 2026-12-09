#!/usr/bin/env bash
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
# render-grill.sh — render a listening A/B of the subroar GRILL distortion (GrillDist.hpp) at
# Drive 40 / 70 / 100, from the built-in dub bass line or from your own file.
#
#   tools/audition/render-grill.sh                 # built-in demo (8 s, 70 bpm, sub line + kick)
#   tools/audition/render-grill.sh mix.wav         # any WAV/AIFF/FLAC/MP3 (summed to mono, peak -3 dB)
#
# Output: tools/audition/out-grill/<name>_{dry,new_d40,new_d70,new_d100}.wav, RMS-matched to the
# dry with one common post-gain (hottest peak at -1 dBFS), so loudness never decides the A/B.
#
# To hear the PRE-2026-10-29 chain next to it (the Hamburger-derived one, not in this tree any more),
# point GRILL_LEGACY at a private copy of the old header whose class was renamed
# subroar_legacy::GrillDistLegacy: GRILL_LEGACY=/path/GrillDist_legacy.hpp tools/audition/render-grill.sh
# It adds old_d40 / old_d70 / old_d100 to the set.
#
# Builds natively (clang++/g++ on this machine): the chain is float, header-only, platform-free.
set -euo pipefail
REPO="$(cd "$(dirname "$0")/../.."; pwd)"
IN="${1:---demo}"
cd "$REPO"
mkdir -p tools/audition/out-grill
if [ "$IN" != "--demo" ] && [ ! -f "$IN" ]; then echo "no such file: $IN" >&2; exit 2; fi
CXX="${CXX:-c++}"
LEGACY=()
if [ -n "${GRILL_LEGACY:-}" ]; then LEGACY=(-DGRILL_LEGACY_INCLUDE="\"$GRILL_LEGACY\""); fi
BIN="$(mktemp -d)/ab_grill"
"$CXX" -std=c++17 -O2 -I native-preamp -I native-preamp/dsp -I native-preamp/dsp/freeverb -I native-preamp/dsp/sampletower \
    "${LEGACY[@]}" native-preamp/dsp/sampletower/AudioFile.cpp tools/audition/ab_grill.cpp -o "$BIN"
"$BIN" "$IN" tools/audition/out-grill
echo
echo "Files are in tools/audition/out-grill/ — listen dry -> new_d40 -> new_d70 -> new_d100."
