#!/usr/bin/env bash
#
# install.sh -- deploy the Ping Pong Tracking System as a systemd service.
#
# Run from the repository root on the Raspberry Pi:
#     sudo ./deploy/install.sh
#
# It installs build dependencies, compiles an optimised (ARM-tuned) binary,
# installs it plus a systemd service, and enables the service to start on boot.
#
set -euo pipefail

REPO_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
SERVICE_USER="${SUDO_USER:-$(id -un)}"
BIN_DEST=/usr/local/bin/pingais
DATA_DIR=/opt/pingais
CONF_DIR=/etc/pingais
UNIT_DEST=/etc/systemd/system/pingais.service

if [[ "${EUID}" -ne 0 ]]; then
    echo "This script must be run with sudo:  sudo ./deploy/install.sh" >&2
    exit 1
fi

echo "==> Repository  : ${REPO_DIR}"
echo "==> Service user: ${SERVICE_USER}"

echo "==> Installing build dependencies"
apt-get update -qq
apt-get install -y build-essential cmake libopencv-dev libssl-dev

echo "==> Building pingais (Release, ARM-tuned)"
sudo -u "${SERVICE_USER}" cmake -S "${REPO_DIR}" -B "${REPO_DIR}/build" \
    -DCMAKE_BUILD_TYPE=Release
sudo -u "${SERVICE_USER}" cmake --build "${REPO_DIR}/build" -j"$(nproc)"

echo "==> Installing binary to ${BIN_DEST}"
install -m 0755 "${REPO_DIR}/build/pingais" "${BIN_DEST}"

echo "==> Creating data directory ${DATA_DIR}"
mkdir -p "${DATA_DIR}"
chown "${SERVICE_USER}:${SERVICE_USER}" "${DATA_DIR}"

echo "==> Installing config to ${CONF_DIR}/pingais.env"
mkdir -p "${CONF_DIR}"
if [[ -f "${CONF_DIR}/pingais.env" ]]; then
    echo "    ${CONF_DIR}/pingais.env already exists -- left unchanged"
else
    install -m 0644 "${REPO_DIR}/deploy/pingais.env" "${CONF_DIR}/pingais.env"
fi

echo "==> Installing systemd unit to ${UNIT_DEST}"
sed "s/__USER__/${SERVICE_USER}/g" "${REPO_DIR}/deploy/pingais.service" \
    > "${UNIT_DEST}"
systemctl daemon-reload
systemctl enable pingais.service

# The service user needs to be in the 'video' group to open the camera.
if ! id -nG "${SERVICE_USER}" | tr ' ' '\n' | grep -qx video; then
    echo "==> Adding ${SERVICE_USER} to the 'video' group (camera access)"
    usermod -aG video "${SERVICE_USER}"
    echo "    NOTE: ${SERVICE_USER} must log out/in (or reboot) for this to apply."
fi

echo
echo "==> Installation complete."
echo
echo "Next steps:"
echo "  1. Edit ${CONF_DIR}/pingais.env   (set SLACK_WEBHOOK_URL, source, etc.)"
echo "  2. If using a video file, copy it into ${DATA_DIR}/"
echo "  3. Start the service  :  sudo systemctl start pingais"
echo "  4. Follow the logs    :  journalctl -u pingais -f"
echo "  5. Open the dashboard :  http://<pi-ip>:8080/"
