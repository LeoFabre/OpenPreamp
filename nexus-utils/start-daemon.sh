#!/usr/bin/env bash
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
# Start the Bela daemon (web IDE / control). systemd respawns it via init.
systemctl start bela_daemon.service && echo "bela_daemon started" || echo "failed"
