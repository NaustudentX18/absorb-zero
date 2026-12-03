#!/usr/bin/env bash
# Install Absorb Zero on the Cardputer Zero and check it on the device.
#
# The device is reached over SSH as the `fogo` user; the launcher lives in
# /usr/share/APPLaunch and is reloaded afterwards so the new entry shows up.

set -euo pipefail

DEVICE="${DEVICE:-192.168.4.11}"
USER="${DEVICE_USER:-fogo}"
DEB="${DEB:-dist/absorb-zero_0.1.0_rev1_arm64.deb}"

here="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$here"

if [[ ! -f "$DEB" ]]; then
    echo "no package at $DEB" >&2
    exit 1
fi

echo "== package =="
dpkg-deb --info "$DEB" | sed -n '2,12p'
dpkg-deb --contents "$DEB" | grep -E "\.desktop|\.png|absorb_zero$" || true

echo "== copy =="
scp -o BatchMode=yes -i ~/.ssh/id_ed25519 "$DEB" "${USER}@${DEVICE}:/tmp/"
scp -o BatchMode=yes -i ~/.ssh/id_ed25519 \
    server/absorb-streamd/absorb_streamd.py \
    server/absorb-streamd/transcode.py \
    "${USER}@${DEVICE}:/tmp/" || true

echo "== install =="
ssh -o BatchMode=yes -i ~/.ssh/id_ed25519 "${USER}@${DEVICE}" \
    "echo '${USER}' | sudo -S dpkg -i /tmp/$(basename "$DEB")" 2>&1 | tail -5

echo "== launcher reload =="
# The M5CardputerZero-APPLaunch process watches /usr/share/APPLaunch/applications/*.desktop;
# it picks up new entries without a restart. We just ensure the binary is executable.
ssh -o BatchMode=yes -i ~/.ssh/id_ed25519 "${USER}@${DEVICE}" \
    "ls -la /usr/bin/absorb_zero /usr/share/APPLaunch/applications/absorb-zero.desktop" 2>&1 | tail -3

echo "== verify =="
ssh -o BatchMode=yes -i ~/.ssh/id_ed25519 "${USER}@${DEVICE}" "
    ls -la /usr/share/APPLaunch/applications/absorb-zero.desktop
    ls -la /usr/share/APPLaunch/share/images/absorb-zero.png
    ls -la /usr/bin/absorb_zero
    cat /usr/share/APPLaunch/applications/absorb-zero.desktop
"
