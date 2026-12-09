#!/usr/bin/env bash
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
# deploy-openpreamp.sh — the "openpreamp_rpc pipeline": build the OpenPreamp-branded stack from this
# working tree and put it on the Bela, all three halves in lockstep (engine shm key, bridge gRPC
# package, SPA bindings). See make-openpreamp-tree.sh for WHY the device is named differently.
#
#   tools/rebrand/deploy-openpreamp.sh                 # every phase, in order
#   tools/rebrand/deploy-openpreamp.sh tree spa        # only those phases (tree is implied by the others
#                                                      # ONLY if the out dir is missing)
# Phases:
#   tree     make-openpreamp-tree.sh -> $OUT
#   spa      npm run build in $OUT/webapp/frontend (dist/)
#   bridge   rsync $OUT to $VPS:~/openpreamp-rpcmig, cross-build in Docker (host tests gate it),
#            fetch target/aarch64-unknown-linux-gnu/release/openpreamp-bridge back to $OUT/
#   engine   rsync $OUT/audio-engine (minus tests/) to $BELA:/root/Bela/projects/audio-engine, CLEAN make
#   deploy   back up /opt/openpreamp/{bridge,dist} (suffix .pre-<stamp>), stop engine + bridge, copy
#            bridge + dist, ~/openpreamp-utils/start-engine.sh (bridge FIRST, then the engine — measured)
#   verify   /api/health, /dev/shm/openpreamp-meters present, e2e-rpc-smoke.sh PKG=openpreamp_rpc on
#            the device, engine log sanity
# Env: OUT (default $TMPDIR/openpreamp-tree), BELA (root@192.168.1.26), VPS (ubuntu@<your-build-host>),
#      PERIOD (16). The engine build happens on the device while the OLD engine keeps running — that
#      costs it underruns (SD + core 0 load), which is fine because it is about to be replaced.
set -euo pipefail
export MSYS_NO_PATHCONV=1
REPO="$(cd "$(dirname "$0")/../.." && pwd)"
OUT="${OUT:-${TMPDIR:-/tmp}/openpreamp-tree}"
BELA="${BELA:-root@192.168.1.26}"
VPS="${VPS:-ubuntu@<your-build-host>}"
PERIOD="${PERIOD:-16}"
SSHB=(ssh -o ConnectTimeout=10 -o BatchMode=yes "$BELA")
SSHV=(ssh -o ConnectTimeout=10 "$VPS")
RS=(rsync -a --delete -e "ssh -o ConnectTimeout=10 -o BatchMode=yes")
PHASES=("$@"); [ ${#PHASES[@]} -eq 0 ] && PHASES=(tree spa bridge engine deploy verify)
want() { local p; for p in "${PHASES[@]}"; do [ "$p" = "$1" ] && return 0; done; return 1; }
say() { printf '\n=== %s ===\n' "$*"; }
quiet() { grep -v -E '^(Debian GNU|Bela Debian|Support:|default username|$)' || true; }   # the Bela's ssh banner

if want tree || [ ! -d "$OUT/audio-engine" ]; then
    say "tree -> $OUT"
    bash "$REPO/tools/rebrand/make-openpreamp-tree.sh" "$OUT"
fi

if want spa; then
    say "spa (npm run build)"
    ( cd "$OUT/webapp/frontend" && npm run build 2>&1 | tail -8 )
    [ -f "$OUT/webapp/frontend/dist/index.html" ] || { echo "no dist/index.html" >&2; exit 1; }
    grep -q '<title>OpenPreamp' "$OUT/webapp/frontend/dist/index.html" || { echo "dist title is not OpenPreamp" >&2; exit 1; }
fi

if want bridge; then
    say "bridge (VPS Docker cross-build, host tests gate it)"
    "${SSHV[@]}" 'mkdir -p ~/openpreamp-rpcmig/webapp/frontend ~/nexus-builds'
    "${RS[@]}" --exclude target/ --exclude node_modules/ "$OUT/webapp/backend/" "$VPS:openpreamp-rpcmig/webapp/backend/"
    "${RS[@]}" "$OUT/webapp/frontend/proto/" "$VPS:openpreamp-rpcmig/webapp/frontend/proto/"
    "${RS[@]}" "$OUT/audio-engine/" "$VPS:openpreamp-rpcmig/audio-engine/"     # build.rs reads ../../audio-engine/Params.h
    "${SSHV[@]}" 'cd ~/openpreamp-rpcmig && log=~/nexus-builds/rpcmig-aarch64-$(date +%s).log && bash webapp/backend/build-bridge-aarch64.sh > "$log" 2>&1; rc=$?; echo "log=$log rc=$rc"; grep -E "test result|FAILED|error\[|error:|fresh aarch64" "$log" | tail -8; exit $rc'
    scp -q "$VPS:openpreamp-rpcmig/webapp/backend/target/aarch64-unknown-linux-gnu/release/openpreamp-bridge" "$OUT/openpreamp-bridge"
    n=$(LC_ALL=C grep -c -a 'openpreamp-meters' "$OUT/openpreamp-bridge" || true); o=$(LC_ALL=C grep -c -a 'nexus-meters' "$OUT/openpreamp-bridge" || true)
    [ "${n:-0}" -gt 0 ] && [ "${o:-0}" -eq 0 ] || { echo "bridge binary shm key wrong (openpreamp=$n nexus=$o)" >&2; exit 1; }
    p=$(LC_ALL=C grep -c -a 'openpreamp_rpc.SystemController' "$OUT/openpreamp-bridge" || true)
    [ "${p:-0}" -gt 0 ] || { echo "bridge binary does not serve openpreamp_rpc" >&2; exit 1; }
    echo "bridge: $(md5sum "$OUT/openpreamp-bridge")"
fi

if want engine; then
    say "engine (rsync + CLEAN make on the device)"
    # tests/ excluded: Bela's Makefile globs *.cpp recursively and test_dsp.cpp has its own main().
    # build/ and the binary are excluded so --delete leaves the previous build in place until make replaces it.
    "${RS[@]}" --exclude 'tests/' --exclude 'build/' --exclude 'audio-engine' "$OUT/audio-engine/" "$BELA:/root/Bela/projects/audio-engine/"
    "${SSHB[@]}" 'mkdir -p /root/Bela/projects/third_party/dubplex-siren-core' 2>&1 | quiet
    "${RS[@]}" "$OUT/third_party/dubplex-siren-core/" "$BELA:/root/Bela/projects/third_party/dubplex-siren-core/"
    "${SSHB[@]}" 'cd /root/Bela && make PROJECT=audio-engine clean >/dev/null 2>&1 || true; g++ -std=c++17 -O3 -g0 -DNDEBUG -mcpu=cortex-a53 -mtune=cortex-a53 -ffast-math -DENGINE_SIREN_OFFCORE -x c++ -S projects/audio-engine/siren/SirenWorkerImpl.inl -o projects/audio-engine/siren_worker_gcc.S || exit 1; make PROJECT=audio-engine CPPFLAGS="-std=c++17 -DENGINE_SIREN_OFFCORE" > /dev/shm/audio-engine-build.log 2>&1; rc=$?; tail -3 /dev/shm/audio-engine-build.log; [ $rc -eq 0 ] || exit $rc; b=/root/Bela/projects/audio-engine/audio-engine; ls -la $b; [ "$(strings $b | grep -c openpreamp-meters)" -gt 0 ] && [ "$(strings $b | grep -c nexus-meters)" -eq 0 ] && echo "engine binary: openpreamp-meters, no nexus-meters"' 2>&1 | quiet
fi

if want deploy; then
    say "deploy (backup, stop, copy, start bridge-first)"
    stamp=$(date +%Y%m%d-%H%M)
    [ -f "$OUT/openpreamp-bridge" ] || { echo "no $OUT/openpreamp-bridge — run the bridge phase" >&2; exit 1; }
    [ -f "$OUT/webapp/frontend/dist/index.html" ] || { echo "no SPA dist — run the spa phase" >&2; exit 1; }
    [ -f "$OUT/openpreamp-utils/start-engine.sh" ] || { echo "no $OUT/openpreamp-utils — run the tree phase" >&2; exit 1; }
    "${SSHB[@]}" "bash ~/openpreamp-utils/stop-engine.sh; bash ~/openpreamp-utils/stop-bridge.sh || true; cp -a /opt/openpreamp/bridge /opt/openpreamp/bridge.pre-$stamp; mv /opt/openpreamp/dist /opt/openpreamp/dist.pre-$stamp; mkdir -p /opt/openpreamp/dist; rm -f /dev/shm/nexus-meters" 2>&1 | quiet
    scp -q "$OUT/openpreamp-bridge" "$BELA:/opt/openpreamp/bridge"
    # Device scripts, generated from nexus-utils/ by the tree (versioned since 2026-12-09). No --delete: the device's
    # own extras (migrate-rebrand.sh, *.bak-*) stay; the previous set is kept as ~/openpreamp-utils.pre-<stamp>.
    "${SSHB[@]}" "cp -a ~/openpreamp-utils ~/openpreamp-utils.pre-$stamp" 2>&1 | quiet
    rsync -a -e "ssh -o ConnectTimeout=10 -o BatchMode=yes" "$OUT/openpreamp-utils/" "$BELA:openpreamp-utils/"
    "${RS[@]}" "$OUT/webapp/frontend/dist/" "$BELA:/opt/openpreamp/dist/"
    "${SSHB[@]}" "chmod +x /opt/openpreamp/bridge; bash ~/openpreamp-utils/start-engine.sh $PERIOD" 2>&1 | quiet
    echo "rollback: ssh $BELA 'cp /opt/openpreamp/bridge.pre-$stamp /opt/openpreamp/bridge; rm -rf /opt/openpreamp/dist; mv /opt/openpreamp/dist.pre-$stamp /opt/openpreamp/dist; rm -rf ~/openpreamp-utils; mv ~/openpreamp-utils.pre-$stamp ~/openpreamp-utils; ~/openpreamp-utils/start-engine.sh' (+ git history for the engine sources)"
fi

if want verify; then
    say "verify"
    "${SSHB[@]}" 'sleep 2; echo "health: $(curl -s -m 5 http://127.0.0.1:8080/api/health)"; [ -e /dev/shm/openpreamp-meters ] && echo "OK shm /dev/shm/openpreamp-meters" || echo "FAIL no /dev/shm/openpreamp-meters"; [ -e /dev/shm/nexus-meters ] && echo "FAIL stale /dev/shm/nexus-meters" || true; grep -E "SampleTower|warmup|WARNING|FAILED" /dev/shm/audio-engine.log | head -5; PKG=openpreamp_rpc HOST=127.0.0.1:8080 bash ~/openpreamp-utils/e2e-rpc-smoke.sh' 2>&1 | quiet
fi
echo; echo "done: ${PHASES[*]}"
