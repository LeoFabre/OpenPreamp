#!/usr/bin/env bash
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
# triage-hang.sh — run this the moment the Bela answers again, after it has gone
# unreachable. Collects the evidence that distinguishes the three hypotheses for
# the ~daily disappearances. Read-only: it changes nothing on the device.
#
# THE DISCRIMINATING QUESTION IS THE FIRST ONE: did it REBOOT, or did it stay up
# and only lose the network?
#
#   uptime small  -> it rebooted        -> power/brownout, watchdog, kernel panic
#   uptime large  -> it never rebooted  -> DHCP/network, sshd killed, userspace wedged
#
# Everything below that exists to narrow whichever branch you land in.
#
# Usage: triage-hang.sh [user@host]     (default root@192.168.1.26)
set -uo pipefail
DEV="${1:-${NATIVE_BENCH_DEV:-root@192.168.1.26}}"
SSH=(ssh -o StrictHostKeyChecking=accept-new -o ConnectTimeout=25 -o BatchMode=yes)

STAMP="$(date +%Y%m%d-%H%M%S)"
OUT="triage-${STAMP}.txt"

echo "=== triage $DEV @ $STAMP ==="
"${SSH[@]}" "$DEV" 'bash -s' <<'REMOTE' 2>&1 | tee "$OUT"
set -uo pipefail
hr() { printf '\n── %s ──\n' "$1"; }

hr "1. REBOOTED OR NOT (the discriminating question)"
echo "now:        $(date -Is)"
echo "booted at:  $(uptime -s)"
echo "uptime:     $(uptime -p)"
echo "load:       $(cut -d' ' -f1-3 /proc/loadavg)"

hr "2. BOOT HISTORY — more boots than you expect means it is power-cycling"
if [ -d /var/log/journal ]; then
    echo "journal is PERSISTENT (previous boots are readable):"
    journalctl --list-boots 2>/dev/null | tail -8
else
    echo "journal is VOLATILE (/var/log/journal absent) — the previous boot's logs"
    echo "are GONE on every reboot. This alone is why the health logger below matters."
fi
command -v last >/dev/null && { echo; echo "wtmp reboot records:"; last -x reboot 2>/dev/null | head -8; }

hr "3. KERNEL COMPLAINTS — power, OOM, SD, panic, watchdog"
dmesg -T 2>/dev/null | grep -iE 'oom|killed process|out of memory|undervolt|voltage|brownout|mmc[0-9]|i/o error|ext4-fs error|panic|watchdog|thermal|throttl' | tail -40 \
  || echo "(nothing matched — dmesg may have wrapped since the event)"

hr "4. MEMORY — 442 MB is the standing constraint"
free -m
echo
echo "top RSS:"; ps -eo rss,comm --sort=-rss 2>/dev/null | head -8
echo
echo "OOM score of the things that matter:"
for p in native-preamp bridge sshd; do
    pid=$(pgrep -f "$p" | head -1)
    [ -n "${pid:-}" ] && echo "  $p (pid $pid): oom_score=$(cat /proc/$pid/oom_score 2>/dev/null)"
done

hr "5. tmpfs — /dev/shm EATS RAM, and the engine logs there continuously"
df -h /dev/shm / 2>/dev/null
echo
ls -la /dev/shm 2>/dev/null | head -15
echo
echo "engine log size: $(du -h /dev/shm/native-preamp.log 2>/dev/null | cut -f1 || echo absent)"

hr "6. NETWORK — is the address even the one we think it is?"
ip -br addr 2>/dev/null
echo; ip route 2>/dev/null
echo; echo "DHCP lease:"; grep -hE 'fixed-address|expire' /var/lib/dhcp/*.leases 2>/dev/null | tail -6 || echo "(no dhclient leases)"

hr "7. WHAT IS ACTUALLY RUNNING"
for p in native-preamp bridge; do
    pgrep -af "$p" 2>/dev/null | head -3 || echo "$p: NOT RUNNING"
done
echo
echo "engine log tail:"; tail -5 /dev/shm/native-preamp.log 2>/dev/null || echo "(no engine log)"

hr "8. THERMAL"
for z in /sys/class/thermal/thermal_zone*/temp; do
    [ -r "$z" ] && echo "$z: $(awk '{printf "%.1f C\n", $1/1000}' "$z")"
done 2>/dev/null || echo "(no thermal zones)"

hr "9. HEALTH LOGGER — the last minutes before the hang, if installed"
if [ -f /var/log/nexus-health.log ]; then
    echo "last 25 lines BEFORE the gap (look for the timestamp jump):"
    tail -25 /var/log/nexus-health.log
else
    echo "not installed — see nexus-utils/health-logger.sh."
    echo "Without it, a hang that takes the box down leaves NO evidence: the engine"
    echo "log lives in tmpfs and journald here is volatile, so both die with the box."
fi
REMOTE

echo
echo "=== saved to $OUT ==="
