#!/usr/bin/env bash
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
# Show what's running (native engine + bridge) + CPU + last underrun count.
echo "== Nexus status =="
# native engine: comm is EVL-renamed ("native-preamp:N"), so detect via /proc/exe.
NATIVE_PIDS=$(ls -l /proc/*/exe 2>/dev/null | grep -F 'projects/native-preamp/native-preamp' | grep -oE '/proc/[0-9]+/' | grep -oE '[0-9]+' | tr '\n' ' ')
[ -n "$NATIVE_PIDS" ] && echo "native:  RUNNING (pid ${NATIVE_PIDS})" || echo "native:  stopped"
pgrep -x bridge >/dev/null && echo "bridge:  RUNNING" || echo "bridge:  stopped"
[ -f /dev/shm/native-preamp.log ] && echo "native underruns (last run): $(grep -oE 'underrunCount=[0-9]+' /dev/shm/native-preamp.log | tail -1)"
printf "daemon:  %s\n" "$(systemctl is-active bela_daemon.service 2>/dev/null)"
echo "-- top CPU (excl. shell) --"
ps -eo pid,pcpu,pmem,comm --sort=-pcpu | grep -vE "ps$|sshd|bash|^ *PID" | head -5
echo "-- cpu isolation: $(cat /sys/devices/system/cpu/isolated 2>/dev/null || echo none) --"
command -v evl >/dev/null && { echo "-- evl ps --"; evl ps 2>/dev/null; }
printf "rt-tuning: %s/6 on\n" "$(/root/nexus-utils/bela-rt-tuning.sh status 2>/dev/null | grep -c '\[on\]')"
