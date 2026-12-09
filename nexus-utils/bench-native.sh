#!/usr/bin/env bash
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
# Soak a native Bela binary, read Bela's cumulative underrunCount.
# Usage: bench-native.sh [period=16] [secs=150]
# Env:   NATIVE_BENCH_DEV  (default root@192.168.1.26) — override host if needed.
#
# Robustness: explicit SSH opts so a fresh/changed known_hosts entry never blocks
# the run non-interactively; the kill step never aborts the script; a single SSH
# session does kill+soak+parse (fewer connection points). Validity-gated like
# bench.sh: a run that failed to init, or printed no counter, reports INVALID
# instead of a misleading 0.
set -uo pipefail

PERIOD="${1:-16}"; SECS="${2:-150}"
DEV="${NATIVE_BENCH_DEV:-root@192.168.1.26}"
SSH=(ssh -o StrictHostKeyChecking=accept-new -o ConnectTimeout=10 -o BatchMode=yes)

"${SSH[@]}" "$DEV" "PERIOD='$PERIOD' SECS='$SECS' bash -s" <<'REMOTE'
set -uo pipefail
pkill -f '^\./sushi( |$)' 2>/dev/null || true
# EVL renames the RT thread comm to "native-preamp:N" (15-char truncated), so
# `pkill -x native-preamp` / killall match NOTHING. Kill by anchored cmdline
# (survives the rename) AND by /proc/<pid>/exe (truth even for a "(deleted)"
# inode after a rebuild). NEVER bare `pkill -f native-preamp` (matches this ssh).
pkill -f '^\./native-preamp( |$)' 2>/dev/null || true
for pp in $(ls -l /proc/*/exe 2>/dev/null | grep -F 'projects/native-preamp/native-preamp' | grep -oE '/proc/[0-9]+/' | grep -oE '[0-9]+'); do
    kill -9 "$pp" 2>/dev/null || true
done
sleep 2
rm -f /dev/shm/sem.twine_*
cd /root/Bela/projects/native-preamp || { echo "INVALID -p${PERIOD}: project dir missing"; exit 1; }
# --kill-after: the EVL RT thread can ignore SIGTERM (it renames its comm and
# may not run a clean signal handler under load), which left a bare
# `timeout --signal=TERM` hung indefinitely holding the audio device. Escalate
# to SIGKILL 5 s after the TERM so the soak always terminates. The cumulative
# underrunCount is already in the log before either signal, so the parse below
# is unaffected by which signal stopped it.
timeout --signal=TERM --kill-after=5 "$SECS" ./native-preamp -p "$PERIOD" --high-performance-mode > /dev/shm/native-bench.log 2>&1 || true
if grep -qiE 'unable to|failed to|cannot|already running' /dev/shm/native-bench.log; then
    echo "INVALID -p${PERIOD}: init error"; tail -5 /dev/shm/native-bench.log; exit 1
fi
u=$(grep -oE 'underrunCount=[0-9]+' /dev/shm/native-bench.log | tail -1 | grep -oE '[0-9]+')
u=${u:-MISSING}
if [ "$u" = MISSING ]; then
    echo "INVALID -p${PERIOD}: no counter line (binary may not have printed)"; tail -5 /dev/shm/native-bench.log; exit 1
fi
awk -v u="$u" -v s="$SECS" -v p="$PERIOD" 'BEGIN{printf "NATIVE -p%s %ds : underruns=%d (%.3f/s)\n", p, s, u, u/s}'
REMOTE
