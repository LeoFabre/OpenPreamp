#!/usr/bin/env bash
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
# Stop the Bela daemon. Needed for clean low-latency benchmarks — it steals CPU
# from the audio thread (and RAM headroom is ~zero with it running), which
# inflates underruns at small buffer sizes. Restart with start-daemon.sh.
systemctl stop bela_daemon.service && echo "bela_daemon stopped" || echo "failed"
pkill -9 -x node 2>/dev/null || true
