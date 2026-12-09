#!/usr/bin/env bash
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
# Start the WHOLE Nexus stack: the bridge (which also serves the React SPA) +
# the native-preamp Bela engine (the native C++ audio path — NOT sushi).
#
# There is no third process for "the front": the SPA is a static bundle served
# by the bridge out of STATIC_DIR (/opt/nexus/dist). Starting the bridge starts
# the front — this script checks the bundle is actually there and says so.
#
# ── ORDER IS BRIDGE-FIRST, AND IT IS MEASURED — DO NOT SWAP IT ────────────────
# Launching the bridge loads a multi-MB binary off the SD card, and on this SoC
# an SD read stalls the memory bus long enough to blow a 0.33 ms RT budget. Do
# that while the engine is already rendering and you get a burst of underruns.
# Measured on-device (44.1 kHz, -p16, 60 s quiet windows, no ssh during the run):
#   engine restarted, bridge already up ..  0 underruns / 171 000 blocks (maxUs 289)
#   engine started, THEN bridge .......... 26 underruns / 179 000 blocks (maxUs 292)
#   bridge started, THEN engine ..........  0 underruns / 162 000 blocks (maxUs 283)
# Read row 1 carefully: it is what isolates the cause. A bridge that is merely
# RUNNING costs nothing (matching the documented "0 underruns with the bridge
# on"); it is the LAUNCH that hurts. The 26 arrived in two bursts (t≈2.08 s and
# t≈5.19 s) with every dt far BELOW the 363 µs budget — external bus stalls, not
# DSP cost. Starting the bridge first moves that SD work into a window where no
# RT thread is live yet; the bridge does not need the engine up (it retries the
# control channel), which is what makes the safe order also the working order.
# Corollary: restarting the bridge ALONE on a live engine still costs that
# burst. Expected, not a regression — bring the stack up through this script.
#
# The engine is stopped first via the robust kill (EVL-rename / deleted-binary
# safe), then launched detached, logging to tmpfs (NEVER the SD card for an RT
# process).
#
# Usage:
#   ./start-native.sh [period=16]                 run HERE (on the device)
#   ./start-native.sh -ip <addr> [period=16]      drive a REMOTE device
#
# `-ip` makes this script usable straight from the workstation: it pushes THIS
# copy to the target (the repo is the source of truth for the device's
# ~/nexus-utils/) and runs it there, so you never launch a stale on-device
# version. `bela.local` does not resolve everywhere — that is what the flag is
# for. The address may be an IP or a hostname; DEV_USER (default root) sets the
# ssh user.
#
# Env overrides:
#   ENGINE_ONLY=1   do not START the bridge + front; restart the engine only.
#                   It does NOT stop a bridge that is already running (verified)
#                   — that is deliberate, so an engine restart never drops the
#                   UI out from under you. For a genuinely bridge-free bench,
#                   run stop-bridge.sh first.
#   STATIC_DIR      SPA bundle dir, checked here and passed to the bridge
#                   (default /opt/nexus/dist)
#   DEV_USER        ssh user for -ip (default root)
#   URL_HOST        host printed in the final URL (default `hostname`.local;
#                   -ip sets it to the address you passed)
#   BRIDGE_LISTEN, NATIVE_CTRL_ADDR, NEXUS_METERS_HZ_MAX, ... — every
#   start-bridge-native.sh override is inherited through the environment
#   (and forwarded across ssh by -ip).
set -uo pipefail
PROJ=/root/Bela/projects/native-preamp
LOG=/dev/shm/native-preamp.log
HERE="$(cd "$(dirname "$0")" && pwd)"
ENGINE_ONLY="${ENGINE_ONLY:-0}"
STATIC_DIR="${STATIC_DIR:-/opt/nexus/dist}"
export STATIC_DIR
bridge_failed=0

usage() {
    cat <<'USAGE'
Usage:
  start-native.sh [period=16]              run HERE (on the device)
  start-native.sh -ip <addr> [period=16]   push this script to <addr> and run it there
Env: ENGINE_ONLY=1 (engine alone), STATIC_DIR, DEV_USER, URL_HOST,
     BRIDGE_LISTEN, NATIVE_CTRL_ADDR, NEXUS_METERS_HZ_MAX
USAGE
}

# ── 0. Args ───────────────────────────────────────────────────────────────────
PERIOD=""
DEV_IP=""
while [ $# -gt 0 ]; do
    case "$1" in
        -ip|--ip)
            DEV_IP="${2:-}"
            case "$DEV_IP" in
                ''|-*) echo "-ip needs an address (e.g. -ip 192.168.1.26)"; exit 2 ;;
            esac
            shift 2 ;;
        -h|--help) usage; exit 0 ;;
        -*) echo "unknown option: $1"; usage; exit 2 ;;
        *)  PERIOD="$1"; shift ;;
    esac
done
PERIOD="${PERIOD:-16}"
case "$PERIOD" in ''|*[!0-9]*) echo "period must be an integer (got '$PERIOD')"; exit 2 ;; esac

# ── 0b. Remote mode: push this script to the device and run it there ──────────
if [ -n "$DEV_IP" ]; then
    TARGET="${DEV_USER:-root}@${DEV_IP}"
    export MSYS_NO_PATHCONV=1   # keep Git-Bash/MSYS from mangling the remote paths
    ssh -o BatchMode=yes "$TARGET" 'mkdir -p /root/nexus-utils' \
        || { echo "cannot reach $TARGET over ssh"; exit 1; }
    scp -q "$0" "$TARGET:/root/nexus-utils/start-native.sh" \
        || { echo "could not push start-native.sh to $TARGET"; exit 1; }
    # Forward only the knobs that are actually set, so the remote defaults stay
    # in charge of everything else. URL_HOST is forced to the address the user
    # gave us — the device's own `hostname`.local is exactly what did not resolve.
    remote_env="URL_HOST=$(printf %q "$DEV_IP")"
    for v in ENGINE_ONLY STATIC_DIR BRIDGE_LISTEN NATIVE_CTRL_ADDR NEXUS_METERS_HZ_MAX; do
        eval "val=\${$v:-}"
        [ -n "${val:-}" ] && remote_env="$remote_env $v=$(printf %q "$val")"
    done
    exec ssh -o BatchMode=yes "$TARGET" \
        "chmod +x /root/nexus-utils/start-native.sh; \
         $remote_env bash /root/nexus-utils/start-native.sh $PERIOD"
fi

# ── 1. Stop the engine first ──────────────────────────────────────────────────
# Frees the audio device AND guarantees no RT thread is live while the bridge
# does its SD-backed startup below.
# (Robust stop — never `pkill -x native-preamp`; EVL renames the thread.)
bash "$HERE/stop-native.sh" || { echo "could not free the audio device — aborting"; exit 1; }

# ── 2. Front + bridge, while nothing is rendering ─────────────────────────────
if [ "$ENGINE_ONLY" != "0" ]; then
    # Deliberately does NOT stop a running bridge — see the header. Say which it
    # is, so a bench never silently runs with a bridge the operator forgot about.
    if pgrep -x bridge >/dev/null 2>&1; then
        echo "ENGINE_ONLY set — not starting the bridge, but one is ALREADY RUNNING"
        echo "  (stop-bridge.sh first if this is a bridge-free bench)."
    else
        echo "ENGINE_ONLY set — bridge + front NOT started (none running)."
    fi
else
    # Non-fatal: a bridge with no bundle still serves the control API, so the
    # engine + gRPC path stay usable. Warn loudly instead of refusing to start.
    if [ -f "$STATIC_DIR/index.html" ]; then
        echo "front: SPA bundle present ($STATIC_DIR)"
    else
        echo "front: WARNING — no index.html under $STATIC_DIR, the UI will 404."
        echo "       deploy it from the workstation: ./deploy-webapp.sh (SKIP_BRIDGE=1 for SPA-only)."
    fi
    # A bridge failure must NOT cost us the audio path: record it and carry on to
    # the engine, then report it at the end with a non-zero exit.
    if ! bash "$HERE/start-bridge-native.sh"; then
        bridge_failed=1
        echo "bridge FAILED — continuing to the engine so audio still comes up."
    fi
fi

# ── 3. Engine ─────────────────────────────────────────────────────────────────
rm -f "$LOG" /dev/shm/sem.twine_* 2>/dev/null || true
cd "$PROJ" || { echo "project dir missing: $PROJ"; exit 1; }
# --high-performance-mode: on EVL, Bela POLLS the PRU (BELA_USE_POLL, core/PRU.cpp) every period/4 = 90.7 us at -p16,
# so a ready block could wait up to 90 us before render(). The flag polls every period/16 (22.7 us) on the isolated
# audio core: all features on, 7-13 underruns per 10 min -> 0 (soak 2026-12-07). Benches use it too, to match.
nohup ./native-preamp -p "$PERIOD" --high-performance-mode > "$LOG" 2>&1 &
disown
sleep 3

if grep -qiE 'unable to|failed to|cannot|already running|Error' "$LOG"; then
    echo "native-preamp FAILED to start:"; tail -8 "$LOG"; exit 1
fi
# Count matches via a capture — NOT `if ls|grep -q`: under `set -o pipefail`,
# `ls -l /proc/*/exe` exits non-zero whenever a /proc/<pid> vanishes mid-scan
# (a process exited), which would poison the pipeline status even on a match.
running=$(ls -l /proc/*/exe 2>/dev/null | grep -cF 'projects/native-preamp/native-preamp' || true)
if [ "${running:-0}" -gt 0 ]; then
    echo "native-preamp started (-p${PERIOD}) -> $LOG"
    grep -oE 'underrunCount=[0-9]+' "$LOG" | tail -1 || true
else
    echo "native-preamp NOT running:"; tail -8 "$LOG"; exit 1
fi

# ── 4. Report ─────────────────────────────────────────────────────────────────
if [ "$bridge_failed" != "0" ]; then
    echo "engine is UP but the bridge is DOWN (no UI, no control);"
    echo "  retry the bridge alone with ~/nexus-utils/start-bridge-native.sh"
    exit 1
fi
if [ "$ENGINE_ONLY" != "0" ]; then
    echo "engine up (-p${PERIOD}); bridge + front skipped."
    exit 0
fi
# Report the port the bridge actually got (same default as start-bridge-native.sh)
# and the host the caller can actually reach: `hostname`.local locally, or the
# address that was passed to -ip when we were driven from a workstation.
PORT="${BRIDGE_LISTEN:-0.0.0.0:8080}"; PORT="${PORT##*:}"
echo "stack up: bridge + front + engine -p${PERIOD} -> http://${URL_HOST:-$(hostname).local}:${PORT}"
