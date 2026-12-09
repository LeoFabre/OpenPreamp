#!/usr/bin/env bash
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
# Start the Nexus bridge in NATIVE mode (native-preamp engine, NOT sushi).
#
# The bridge serves the React SPA from STATIC_DIR and talks to the native
# engine's control channel over TCP.  Do NOT use the regular start-bridge.sh
# for this — that script sets SUSHI_ADDR which puts the bridge into sushi-proxy
# mode (incompatible with native-preamp).
#
# Usage:
#   ./start-bridge-native.sh
#
# Env overrides:
#   BRIDGE_LISTEN=0.0.0.0:8080        bind address
#   NATIVE_CTRL_ADDR=127.0.0.1:51099  native-preamp control channel TCP addr
#   STATIC_DIR=/opt/nexus/dist        built React app (index.html at its root)
#   NEXUS_METERS_HZ_MAX=60            meters WS server rate cap (1..=60; client picks ?hz=)
set -euo pipefail
BIN=/opt/nexus/bridge
export BRIDGE_LISTEN="${BRIDGE_LISTEN:-0.0.0.0:8080}"
export NATIVE_CTRL_ADDR="${NATIVE_CTRL_ADDR:-127.0.0.1:51099}"
export STATIC_DIR="${STATIC_DIR:-/opt/nexus/dist}"
# Lift the meters rate cap to the bridge's ceiling (60 Hz) so the webapp can
# stream meters as fast as it renders. The shm read + WS send is lock-free on
# the non-RT core (~0.1% CPU); the RT engine writes the shm every block anyway.
export NEXUS_METERS_HZ_MAX="${NEXUS_METERS_HZ_MAX:-60}"
# Explicitly unset SUSHI_ADDR so the bridge cannot accidentally fall back to
# sushi-proxy mode if the env was inherited from a prior shell session.
unset SUSHI_ADDR

# Exact-name kill only: the binary's comm is "bridge". NEVER `pkill -f /opt/nexus/bridge`
# — that string also matches the SSH session's cmdline and would kill your shell.
pkill -x bridge 2>/dev/null || true
sleep 1

nohup "$BIN" > /dev/shm/nexus-bridge.log 2>&1 &
sleep 2

if pgrep -x bridge >/dev/null; then
    echo "bridge (native mode) started (${BRIDGE_LISTEN} -> native ${NATIVE_CTRL_ADDR}, static ${STATIC_DIR}) -> /dev/shm/nexus-bridge.log"
else
    echo "bridge FAILED to start — last log lines:"; tail -10 /dev/shm/nexus-bridge.log
    exit 1
fi
