# WiEvac Raspberry Pi 5 controller

Dịch vụ cục bộ cho ESP32-S3 synthetic simulator:

- nhận FEATURE UDP 8888 và telemetry UDP 8890;
- gửi authenticated CONTROL/GRANT đến UDP 8889;
- registry theo full MAC UID, boot ID, sequence và lifecycle;
- pressure-aware orchestration vẫn phục vụ Critical node;
- SQLite bounded writer/retention;
- REST, WebSocket và dashboard cục bộ TCP 8000;
- experiment thật cho scenario/rate/body 150/175/200/variable/loss.

Chạy phát triển:

```bash
python3 -m venv .venv
. .venv/bin/activate
pip install -r requirements.txt
cp config/wievac.example.yaml wievac.local.yaml
export WIEVAC_CONFIG="$PWD/wievac.local.yaml"
export WIEVAC_SESSION_SECRET="$(openssl rand -hex 32)"
export WIEVAC_CONTROL_HMAC_KEY='<key-trùng-S3>'
PYTHONPATH=src wievac-admin --username admin
PYTHONPATH=src pytest -q
PYTHONPATH=src wievac-pi --config "$WIEVAC_CONFIG"
```

Cài systemd:

```bash
sudo bash deploy/install_pi.sh
sudoedit /etc/wievac-pi/wievac.env
sudo -u wievac /opt/wievac-pi/.venv/bin/wievac-admin --username admin
sudo systemctl enable --now wievac-pi
```

Không giữ placeholder secret/key. Mở `http://10.42.0.1:8000`.

Hướng dẫn hotspot, firewall, API, packet capture và test end-to-end:
[`../HUONG_DAN_VAN_HANH_HE_THONG.md`](../HUONG_DAN_VAN_HANH_HE_THONG.md).
