#!/usr/bin/env bash
# SPDX-License-Identifier: PolyForm-Shield-1.0.0
# Provision a Bela (PocketBeagle2, Bookworm EVL image) with the Nexus RT setup
# for the NATIVE engine (sushi is no longer part of the stack):
#   1. kernel cmdline: isolcpus=1-3 irqaffinity=0 nohz_full=1-3 rcu_nocbs=1-3
#      (+ a "no-isol" fallback boot entry preserving the original cmdline)
#   2. nexus-utils/ operational scripts -> /root/nexus-utils/ (incl. bela-rt-tuning.sh)
#   3. RT appliance tuning turned on
#   4. reboot + verification
#
# This sets up the RT environment only. The native engine binary itself is built
# on-device (`make -C /root/Bela PROJECT=native-preamp`) and started via
# start-native.sh; the bridge + SPA are deployed by deploy-webapp.sh. A full,
# reproducible image build is the subject of the appliance specs (piece 3,
# docs/superpowers/specs/).
#
# Run from the repo root on the dev machine:
#   nexus-utils/provision-bela.sh root@<bela-ip>
#
# Requirements on the target: Bookworm Bela image with EVL kernel (6.12+),
# /boot/firmware/extlinux/extlinux.conf, root SSH access.
set -euo pipefail

BELA="${1:?Usage: $0 root@<bela-ip>}"
REPO="$(cd "$(dirname "$0")/.." && pwd)"
SSH="ssh -o StrictHostKeyChecking=no ${BELA}"
CMDLINE_ADD="isolcpus=1-3 irqaffinity=0 nohz_full=1-3 rcu_nocbs=1-3"
EXTLINUX=/boot/firmware/extlinux/extlinux.conf

push() {  # push <local> <remote>  (sftp can be flaky -> cat over ssh)
    ${SSH} "cat > '$2'" < "$1"
}

echo "== 1. Kernel cmdline (${CMDLINE_ADD}) =="
if ${SSH} "grep -q 'isolcpus=1-3' ${EXTLINUX}"; then
    echo "   already provisioned — skipping cmdline edit"
else
    ${SSH} "cp ${EXTLINUX} ${EXTLINUX}.pre-nexus"
    # Append our flags to the default entry's append line, and clone the
    # original default entry as a 'no-isol' fallback (selectable over serial).
    ${SSH} "python3 - <<'PYEOF'
import re
p = '${EXTLINUX}'
s = open(p).read()
m = re.search(r'(label microSD \(default\)\n(?:    .*\n)+)', s)
assert m, 'default extlinux entry not found'
block = m.group(1)
fallback = block.replace('label microSD (default)', 'label microSD (no-isol)')
patched = block.replace('net.ifnames=0', 'net.ifnames=0 ${CMDLINE_ADD}', 1)
s = s.replace(block, patched + '\n' + fallback)
open(p, 'w').write(s)
print('extlinux.conf patched')
PYEOF"
fi

echo "== 2. Nexus scripts (incl. bela-rt-tuning.sh) =="
${SSH} "mkdir -p /root/nexus-utils"
for f in "${REPO}"/nexus-utils/*.sh; do
    push "$f" "/root/nexus-utils/$(basename "$f")"
done
${SSH} "chmod +x /root/nexus-utils/*.sh"

echo "== 3. RT appliance tuning =="
${SSH} "/root/nexus-utils/bela-rt-tuning.sh on"

echo "== 4. Reboot + verify =="
${SSH} reboot || true
echo "   waiting for reboot..."
sleep 45
for i in 1 2 3 4 5 6; do
    if ${SSH} "true" 2>/dev/null; then break; fi
    sleep 15
done
${SSH} "echo -n 'isolated: '; cat /sys/devices/system/cpu/isolated; echo -n 'nohz_full: '; cat /sys/devices/system/cpu/nohz_full"
echo "Provisioning done. Build + start the native engine on the device:"
echo "  ssh ${BELA} 'make -C /root/Bela PROJECT=native-preamp && ~/nexus-utils/start-native.sh'"
echo "  then deploy the webapp from the dev machine:  ./deploy-webapp.sh"
echo "(recovery: ${EXTLINUX}.pre-nexus or the 'no-isol' boot entry)"
