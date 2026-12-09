#!/usr/bin/env bash
# Deploy the OpenPreamp webapp (SPA + nexus-bridge) to Bela.
#
# The Python backend is gone: the SPA talks gRPC-Web to the native engine
# through the Rust nexus-bridge, which also serves the SPA and the sample-upload
# endpoint.
#
# This script:
#   1. Builds the SPA (webapp/frontend -> dist/)
#   2. Copies dist/ to /opt/nexus/dist
#   3. Deploys the cross-built bridge binary to /opt/nexus/bridge (if present,
#      unless SKIP_BRIDGE is set)
#   4. (Re)starts the bridge via nexus-utils
#
# Prerequisites:
#   - Bela reachable at bela.local (USB connection)
#   - For step 3: an aarch64 bridge binary at
#     webapp/backend/target/aarch64-unknown-linux-gnu/release/nexus-bridge
#     (see webapp/backend/README.md for the cross-build)
#
# NOTE: the up-to-date bridge binary lives in the VPS Docker build volume, NOT
# in the host target/. A binary left in target/ is usually STALE — deploying it
# would overwrite the good on-device bridge. For frontend-only deploys, set
# SKIP_BRIDGE=1 to leave the deployed bridge untouched.
#
# Usage:
#   ./deploy-webapp.sh                      # default target root@bela.local
#   BELA=root@192.168.1.26 ./deploy-webapp.sh
#   SKIP_BRIDGE=1 ./deploy-webapp.sh        # SPA only, keep the deployed bridge

set -euo pipefail
export MSYS_NO_PATHCONV=1

BELA="${BELA:-root@bela.local}"
SKIP_BRIDGE="${SKIP_BRIDGE:-0}"
SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
SPA_DIR="${SCRIPT_DIR}/webapp/frontend"
BRIDGE_BIN="${SCRIPT_DIR}/webapp/backend/target/aarch64-unknown-linux-gnu/release/nexus-bridge"

echo "=== Deploying OpenPreamp Webapp to Bela ==="

# ── 1. Build SPA ──────────────────────────────────────────────────────────────
echo "[1/4] Building SPA..."
(cd "${SPA_DIR}" && npm run build)

# ── 2. Deploy SPA ─────────────────────────────────────────────────────────────
echo "[2/4] Deploying SPA to /opt/nexus/dist..."
ssh "${BELA}" "rm -rf /opt/nexus/dist && mkdir -p /opt/nexus/dist"
scp -r "${SPA_DIR}/dist/"* "${BELA}:/opt/nexus/dist/"

# ── 3. Deploy bridge binary (optional) ────────────────────────────────────────
if [ "${SKIP_BRIDGE}" != "0" ]; then
    echo "[3/4] SKIP_BRIDGE set — keeping the deployed bridge (SPA-only deploy)."
elif [ -f "${BRIDGE_BIN}" ]; then
    echo "[3/4] Deploying nexus-bridge binary to /opt/nexus/bridge..."
    ssh "${BELA}" "~/nexus-utils/stop-bridge.sh || true"
    scp "${BRIDGE_BIN}" "${BELA}:/opt/nexus/bridge"
    ssh "${BELA}" "chmod +x /opt/nexus/bridge"
else
    echo "[3/4] No local bridge binary (${BRIDGE_BIN}), keeping the deployed one."
fi

# ── 4. Restart bridge (native mode) ───────────────────────────────────────────
echo "[4/4] Restarting nexus-bridge (native mode)..."
ssh "${BELA}" "~/nexus-utils/start-bridge-native.sh"

echo ""
echo "=== Webapp deployment complete ==="
echo "Open UI: http://bela.local:8080"
