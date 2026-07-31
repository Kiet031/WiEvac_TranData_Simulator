#!/usr/bin/env bash
set -euo pipefail
[[ ${EUID} -eq 0 ]] || { echo "Run with sudo to install files; service itself runs as wievac." >&2; exit 1; }
ROOT=$(cd "$(dirname "$0")/.." && pwd)
id -u wievac >/dev/null 2>&1 || useradd --system --home /var/lib/wievac-pi --shell /usr/sbin/nologin wievac
install -d -o wievac -g wievac /opt/wievac-pi /var/lib/wievac-pi /etc/wievac-pi
cp -a "$ROOT"/. /opt/wievac-pi/
python3 -m venv /opt/wievac-pi/.venv
/opt/wievac-pi/.venv/bin/pip install --no-cache-dir -r /opt/wievac-pi/requirements.txt
[[ -f /etc/wievac-pi/wievac.yaml ]] || install -o root -g wievac -m 0640 "$ROOT/config/wievac.example.yaml" /etc/wievac-pi/wievac.yaml
if [[ ! -f /etc/wievac-pi/wievac.env ]]; then
    install -o root -g wievac -m 0640 /dev/null /etc/wievac-pi/wievac.env
    printf '%s\n' \
        'WIEVAC_CONFIG=/etc/wievac-pi/wievac.yaml' \
        'WIEVAC_SESSION_SECRET=REPLACE_WITH_AT_LEAST_32_RANDOM_BYTES' \
        'WIEVAC_CONTROL_HMAC_KEY=REPLACE_WITH_THE_PROVISIONED_NODE_KEY' \
        >> /etc/wievac-pi/wievac.env
fi
chown root:wievac /etc/wievac-pi/wievac.yaml /etc/wievac-pi/wievac.env
chmod 0640 /etc/wievac-pi/wievac.yaml /etc/wievac-pi/wievac.env
install -m 0644 "$ROOT/deploy/wievac-pi.service" /etc/systemd/system/wievac-pi.service
chown -R wievac:wievac /opt/wievac-pi /var/lib/wievac-pi
systemctl daemon-reload
echo "Set WIEVAC_SESSION_SECRET and optional WIEVAC_CONTROL_HMAC_KEY in /etc/wievac-pi/wievac.env, then create admin: sudo -u wievac /opt/wievac-pi/.venv/bin/wievac-admin --username admin"
