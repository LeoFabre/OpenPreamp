#!/usr/bin/env bash
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
# Stop the Nexus bridge.
# Exact-name kill: the binary's comm is "bridge". NEVER `pkill -f /opt/nexus/bridge`
# — that matches the SSH session's cmdline too and would kill your shell.
pkill -x bridge 2>/dev/null || true
sleep 1
pgrep -x bridge >/dev/null && echo "bridge still running?" || echo "bridge stopped"
