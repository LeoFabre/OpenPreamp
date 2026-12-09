#!/usr/bin/env bash
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
# Stop the native-preamp Bela engine cleanly.
#
# WHY THIS IS NOT `pkill -x native-preamp`: EVL renames the RT thread comm to
# "native-preamp:N" at startup (truncated to Linux's 15-char TASK_COMM_LEN), so
# `pkill -x native-preamp`, `pgrep -x native-preamp` and `killall native-preamp`
# all match NOTHING — they silently no-op and leave the engine holding the audio
# device ("Bela is already running in another process" on the next start).
#
# TWO robust handles that survive the rename:
#   1. the cmdline ("./native-preamp -p N") — anchored -f match.
#   2. /proc/<pid>/exe — points at the binary even after a rebuild replaced it
#      (shows "<path> (deleted)"); this is the bulletproof one.
# NEVER use bare `pkill -f native-preamp` — it also matches your SSH session.
set -uo pipefail
GLOB='projects/native-preamp/native-preamp'

pkill -f '^\./native-preamp( |$)' 2>/dev/null || true   # fast path (anchored cmdline)
# Bulletproof: kill anything whose exe IS the native binary (rename/delete-proof).
for p in $(ls -l /proc/*/exe 2>/dev/null | grep -F "$GLOB" | grep -oE '/proc/[0-9]+/' | grep -oE '[0-9]+'); do
    kill -9 "$p" 2>/dev/null || true
done
sleep 2
left=$(ls -l /proc/*/exe 2>/dev/null | grep -cF "$GLOB" || true)
if [ "${left:-0}" -eq 0 ]; then
    echo "native-preamp stopped (audio device free)"
else
    echo "native-preamp STILL running ($left) — inspect with: evl ps"; exit 1
fi
