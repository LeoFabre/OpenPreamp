#!/usr/bin/env bash
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
# Tests hote de la logique pure du firmware : gcc seulement, ni cmake ni pico-sdk.
set -u
cd "$(dirname "$0")"
OUT="${TMPDIR:-/tmp}/nxs-surface-tests"; mkdir -p "$OUT"
CC="${CC:-gcc}"
FLAGS="-std=c11 -Wall -Wextra -Werror -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined"
P=../src/pure
rc=0
build_run() {
    local name="$1"; shift
    if ! $CC $FLAGS -o "$OUT/$name" "$name.c" "$@"; then echo "$name : ECHEC DE COMPILATION"; rc=1; return; fi
    "$OUT/$name" || rc=1
}
build_run test_pot_filter $P/pot_filter.c
build_run test_inputs     $P/inputs.c
build_run test_power      $P/power.c
build_run test_limiter    $P/limiter.c
build_run test_tribuf     $P/tribuf.c
build_run test_link       $P/link.c
build_run test_protocol
build_run test_render     $P/render.c
build_run test_face       $P/face.c
build_run test_anim       $P/anim.c $P/led_geo.c $P/render.c -lm
$CC $FLAGS -o "$OUT/dump_map" dump_map.c $P/render.c $P/led_geo.c || rc=1
python3 check_contract.py "$OUT/dump_map" || rc=1
[ $rc -eq 0 ] && echo "TOUT VERT" || echo "ECHEC"
exit $rc
