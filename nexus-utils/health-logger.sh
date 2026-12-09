#!/usr/bin/env bash
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
# health-logger.sh — one line per minute of machine state, to PERSISTENT storage.
#
# WHY IT WRITES TO THE SD CARD (this is deliberate, not an oversight)
# -------------------------------------------------------------------
# The project rule is "never let an RT process log to the SD card", and it is a
# good rule: a warning-level log to /tmp once caused a self-sustaining underrun
# loop (underrun -> warning -> ~1/s SD flush -> memory-bus stall -> more underruns).
# That failure mode was a HIGH-RATE, EVENT-TRIGGERED flush on the audio thread.
#
# This is the opposite on every axis: a separate non-RT process, on core 0 (the
# non-isolated core), at 1 write per 60 s, niced to the floor. One small append
# per minute is roughly what an idle syslog does.
#
# And it MUST be persistent, because that is the entire point: the engine logs to
# /dev/shm and journald on this image is typically volatile, so when the box hangs
# or power-cycles, both evaporate — taking the only evidence of what happened with
# them. A diagnostic that dies with the patient is not a diagnostic.
#
# WHAT TO READ AFTERWARDS
# -----------------------
# Find the GAP in the timestamps. The last line before it is the state seconds
# before the box went away:
#   * mem_avail collapsing        -> OOM (check which RSS was climbing)
#   * shm_mb climbing all day     -> tmpfs eating RAM; truncate the engine log
#   * temp climbing               -> thermal
#   * everything normal, clean cut-> power/brownout or kernel panic (not software)
# A gap with NO degradation in the final line is itself a strong result: it points
# away from resource exhaustion and toward power or a kernel-level fault.
#
# Install (on device):
#   cp health-logger.sh /root/nexus-utils/ && chmod +x /root/nexus-utils/health-logger.sh
#   cp nexus-health.service /etc/systemd/system/
#   systemctl daemon-reload && systemctl enable --now nexus-health
set -uo pipefail

LOG="${NEXUS_HEALTH_LOG:-/var/log/nexus-health.log}"
INTERVAL="${NEXUS_HEALTH_INTERVAL:-60}"
MAXBYTES="${NEXUS_HEALTH_MAXBYTES:-2000000}"   # rotate at ~2 MB, keep 3 generations

rotate_if_needed() {
    local sz
    sz=$(stat -c %s "$LOG" 2>/dev/null || echo 0)
    if [ "$sz" -gt "$MAXBYTES" ]; then
        rm -f "${LOG}.3"
        [ -f "${LOG}.2" ] && mv "${LOG}.2" "${LOG}.3"
        [ -f "${LOG}.1" ] && mv "${LOG}.1" "${LOG}.2"
        mv "$LOG" "${LOG}.1"
    fi
}

field() { printf '%s=%s ' "$1" "$2"; }

sample() {
    local ts uptime_s memav memfree swap load temp shm engpid brpid engrss brrss under ipaddr
    ts=$(date -Is)
    uptime_s=$(cut -d. -f1 /proc/uptime)
    memav=$(awk '/MemAvailable/{print int($2/1024)}' /proc/meminfo)
    memfree=$(awk '/^MemFree/{print int($2/1024)}' /proc/meminfo)
    swap=$(awk '/SwapFree/{print int($2/1024)}' /proc/meminfo)
    load=$(cut -d' ' -f1 /proc/loadavg)
    temp=$(for z in /sys/class/thermal/thermal_zone*/temp; do
               [ -r "$z" ] && awk '{printf "%.1f", $1/1000}' "$z" && break
           done 2>/dev/null)
    shm=$(du -sm /dev/shm 2>/dev/null | cut -f1)
    engpid=$(pgrep -f '^\./native-preamp( |$)' | head -1)
    brpid=$(pgrep -f '/opt/nexus/bridge' | head -1)
    engrss=$([ -n "${engpid:-}" ] && awk '{print int($1/1024)}' /proc/"$engpid"/statm 2>/dev/null || echo -)
    brrss=$([ -n "${brpid:-}" ] && awk '/VmRSS/{print int($2/1024)}' /proc/"$brpid"/status 2>/dev/null || echo -)
    under=$(grep -oE 'underrunCount=[0-9]+' /dev/shm/native-preamp.log 2>/dev/null | tail -1 | grep -oE '[0-9]+')
    ipaddr=$(ip -4 -br addr show scope global 2>/dev/null | awk '{print $3}' | paste -sd, -)

    {
        field ts "$ts"
        field up_s "$uptime_s"
        field mem_avail_mb "${memav:--}"
        field mem_free_mb "${memfree:--}"
        field swap_free_mb "${swap:--}"
        field load "$load"
        field temp_c "${temp:--}"
        field shm_mb "${shm:--}"
        field engine "${engpid:-DOWN}"
        field engine_rss_mb "${engrss:--}"
        field bridge "${brpid:-DOWN}"
        field bridge_rss_mb "${brrss:--}"
        field underruns "${under:--}"
        field ip "${ipaddr:--}"
        printf '\n'
    } >> "$LOG"
}

renice -n 19 -p $$ >/dev/null 2>&1 || true

# A boot marker makes the gap unmistakable: if you see BOOT right after a gap, it
# rebooted; if the log simply resumes with a large up_s, it never did.
echo "=== BOOT marker: $(date -Is) uptime=$(cut -d. -f1 /proc/uptime)s kernel=$(uname -r) ===" >> "$LOG"

while true; do
    rotate_if_needed
    sample
    sync -f "$LOG" 2>/dev/null || sync   # the last line must survive a hard cut
    sleep "$INTERVAL"
done
