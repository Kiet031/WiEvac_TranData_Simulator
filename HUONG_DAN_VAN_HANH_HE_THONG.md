# Hướng dẫn vận hành WiEvac S3 simulator ↔ Raspberry Pi 5

Cập nhật và kiểm tra lần cuối: 31/07/2026.

## 1. Phạm vi và cảnh báo quan trọng

Hệ thống được mô tả trong tài liệu này chỉ gồm:

1. ESP32-S3 chạy firmware mô phỏng FEATURE tổng hợp tại
   `simulator/esp32s3_feature_node/`.
2. Raspberry Pi 5 chạy controller/orchestrator tại `pi_controller/`.
3. Dashboard Web cục bộ do Pi phục vụ.

Dữ liệu do S3 tạo là **dữ liệu tổng hợp có cấu trúc và xác định theo seed**.
Nó không phải raw CSI, CSI đo được, dữ liệu đám đông thật hay kết quả phân tích
vật lý. Thu CSI thật và DSP nằm ngoài nhiệm vụ này. Thư mục `main/` không được
sửa hoặc build trong nhiệm vụ này.

ESP32 Classic không còn được hỗ trợ. Không dùng target `esp32`, cấu hình Classic,
binary Classic hoặc hướng dẫn Classic cũ.

## 2. Những thay đổi so với bản cũ

| Loại | Thay đổi | Mục đích |
|---|---|---|
| Thêm | Body tổng hợp schema `SYN2`, 150–200 byte | Mỗi byte đều có ý nghĩa; không dùng padding vô nghĩa |
| Thêm | Fixed 150/175/200 và variable 150–200 | Kiểm thử chính xác hợp đồng kích thước |
| Thêm | Lệnh runtime `SET_FEATURE_BODY` type 14 | Experiment trên Web thực sự đổi kích thước body |
| Thêm | GRANT_V2 type 13, quota packet/byte/rate/time | Điều phối FEATURE có giới hạn và đo đếm chính xác |
| Thêm | ALERT_SUMMARY, ACK/retry, discovery epoch | Khởi động emergency và tìm node chưa có trong registry |
| Thêm | Pi REST/WebSocket, SQLite, RBAC/CSRF | Giám sát và điều khiển cục bộ có kiểm soát |
| Sửa | HYBRID phải dùng grant cho luồng duy trì | Không bypass điều phối của Pi |
| Sửa | Emergency có bootstrap tối đa 2 gói/300 ms | Node không im lặng khi chưa kịp nhận grant |
| Sửa | Critical pressure vẫn cấp tối thiểu cho Critical node | Tránh dừng toàn bộ luồng khẩn cấp |
| Sửa | Registry dùng full MAC UID + boot ID | Không gộp hai thiết bị trùng logical node ID |
| Sửa | Experiment gửi body policy, loss, scenario và rate thật | Loại bỏ control chỉ mang tính trình bày |
| Sửa | FEATURE header offset 14 là `sample_count=1`; body dùng `synthetic_value_count` | Không nhầm batch count với schema/body value count |
| Sửa | SYN2 summary được tái tính từ chính series int16 | Dữ liệu mẫu và delta/std/SAD nhất quán, kiểm tra được |
| Sửa | Base/fallback entitlement trong controlled/hybrid | Pi vẫn nhận baseline/WATCH/emergency khi mất grant |
| Sửa | ALERT thuộc P0; P0 burst=1, feature guard=10 ms và mỗi vòng yield | ACK/ALERT và FEATURE không làm đói nhau |
| Sửa | Pressure đa chiều, latency cùng clock, experiment transactional cleanup | Chỉ số có ý nghĩa và test không để lại fault/config bẩn |
| Xóa | ESP32 Classic source/config/build/test/UI | Chỉ còn một target S3 rõ ràng |
| Xóa | Thay đổi tích hợp CSI thật của prompt đã hủy | Giữ nhiệm vụ hiện tại hoàn toàn synthetic |
| Giữ | `main/` và firmware có sẵn trong đó | Ngoài phạm vi; không sửa, không build |

## 3. Kiến trúc và cổng

```text
ESP32-S3 synthetic simulator
  ├─ FEATURE V2  ── UDP 8888 ──► Raspberry Pi 5
  ├─ TELEMETRY   ── UDP 8890 ──► Raspberry Pi 5
  └─ CONTROL     ◄─ UDP 8889 ─── Raspberry Pi 5
                                      │
                                      ├─ SQLite bounded writer
                                      └─ REST + WebSocket + Web : TCP 8000
```

| Luồng | Kích thước/chức năng |
|---|---|
| FEATURE body | 150–200 byte |
| FEATURE V2 header | 32 byte |
| Tổng UDP FEATURE V2 | 182–232 byte |
| Control | Header 34 byte + payload + HMAC 16 byte khi bật |
| Telemetry | HELLO, ACK, HEALTH, DISCOVERY_RESPONSE, ALERT_SUMMARY |

## 4. Chuẩn bị

### 4.1. Phần cứng

- Raspberry Pi 5 có Raspberry Pi OS 64-bit và Wi-Fi AP.
- Một hoặc nhiều board ESP32-S3 có cáp USB dữ liệu.
- Máy Windows cài ESP-IDF 5.2.x; các build hiện tại được xác nhận với 5.2.7.
- Pi và S3 dùng cùng SSID, password, dải `10.42.0.0/24`.

### 4.2. Giá trị mẫu nhất quán

```text
SSID: WiEvac_Pi5
Pi/AP IP: 10.42.0.1
Feature: 8888
Control: 8889
Telemetry: 8890
Web: 8000
```

Không chép password hoặc HMAC key production vào Git. HMAC key trên Pi phải
trùng chính xác với key được provision trong firmware.

## 5. Setup Raspberry Pi 5

### 5.1. Cập nhật và cài gói nền

```bash
sudo apt update
sudo apt install -y python3 python3-venv python3-pip network-manager \
  sqlite3 tcpdump curl
```

### 5.2. Tạo hotspot bằng NetworkManager

Thay `MAT_KHAU_AP` bằng mật khẩu WPA2 từ 8 ký tự trở lên:

```bash
sudo nmcli connection add type wifi ifname wlan0 con-name WiEvac-AP \
  autoconnect yes ssid WiEvac_Pi5
sudo nmcli connection modify WiEvac-AP \
  802-11-wireless.mode ap 802-11-wireless.band bg \
  wifi-sec.key-mgmt wpa-psk wifi-sec.psk 'MAT_KHAU_AP' \
  ipv4.method shared ipv4.addresses 10.42.0.1/24 ipv6.method disabled
sudo nmcli connection up WiEvac-AP
```

Kiểm tra:

```bash
nmcli -f NAME,TYPE,DEVICE,STATE connection show --active
ip -4 address show wlan0
ip route
```

`wlan0` phải có `10.42.0.1/24`. Nếu Pi đã có hotspot đúng thì không cần tạo lại;
chỉ cần xác nhận SSID/IP và dùng đúng chúng trong menuconfig S3.

### 5.3. Firewall tùy chọn

Nếu dùng UFW:

```bash
sudo ufw allow in on wlan0 from 10.42.0.0/24 to any port 8888 proto udp
sudo ufw allow in on wlan0 from 10.42.0.0/24 to any port 8890 proto udp
sudo ufw allow in on wlan0 from 10.42.0.0/24 to any port 8000 proto tcp
sudo ufw reload
```

UDP 8889 là chiều Pi gửi xuống S3 nên không cần listener 8889 trên Pi.

### 5.4. Cài controller

Chép repository lên Pi, vào thư mục `pi_controller`, rồi:

```bash
sudo bash deploy/install_pi.sh
sudoedit /etc/wievac-pi/wievac.env
```

Điền secret thật:

```text
WIEVAC_CONFIG=/etc/wievac-pi/wievac.yaml
WIEVAC_SESSION_SECRET=<chuỗi ngẫu nhiên tối thiểu 32 byte>
WIEVAC_CONTROL_HMAC_KEY=<key trùng với S3>
```

Có thể tạo secret:

```bash
openssl rand -hex 32
```

Kiểm tra `/etc/wievac-pi/wievac.yaml`: IP/cổng/subnet phải khớp mục 3. Tạo admin:

```bash
sudo -u wievac /opt/wievac-pi/.venv/bin/wievac-admin --username admin
```

Mật khẩu phải dài ít nhất 12 ký tự. Khởi động:

```bash
sudo systemctl enable --now wievac-pi
sudo systemctl status wievac-pi --no-pager
sudo journalctl -u wievac-pi -f
```

Kiểm tra cổng:

```bash
sudo ss -lunp | grep -E ':(8888|8890)'
sudo ss -ltnp | grep ':8000'
curl http://127.0.0.1:8000/api/v1/health
```

### 5.5. Chạy thủ công khi phát triển

```bash
cd pi_controller
python3 -m venv .venv
. .venv/bin/activate
pip install -r requirements.txt
cp config/wievac.example.yaml wievac.local.yaml
export WIEVAC_CONFIG="$PWD/wievac.local.yaml"
export WIEVAC_SESSION_SECRET="$(openssl rand -hex 32)"
export WIEVAC_CONTROL_HMAC_KEY='<key-trùng-S3>'
PYTHONPATH=src wievac-admin --username admin
PYTHONPATH=src wievac-pi --config "$WIEVAC_CONFIG"
```

## 6. Cấu hình, build và nạp ESP32-S3

### 6.1. Xử lý lỗi target môi trường

Mở **ESP-IDF PowerShell** tại root repository. Nếu từng build ESP32 Classic:

```powershell
Remove-Item Env:IDF_TARGET -ErrorAction SilentlyContinue
```

Dùng thư mục build riêng `build_s3_sim`. “Thư mục build” là nơi CMake/Ninja
đặt file trung gian và binary; nó không phải source.

### 6.2. Tạo target và mở cấu hình

```powershell
idf.py -C simulator/esp32s3_feature_node -B build_s3_sim `
  -D SDKCONFIG=sdkconfig.s3.local set-target esp32s3

idf.py -C simulator/esp32s3_feature_node -B build_s3_sim `
  -D SDKCONFIG=sdkconfig.s3.local menuconfig
```

Trong `WiEvac ESP32-S3 feature-node simulator`, đặt:

- SSID/password đúng hotspot Pi.
- Pi IPv4 `10.42.0.1`.
- logical node ID, zone ID và label.
- FEATURE wire mode `FEATURE_V2_150_200`.
- body default 150, 175 hoặc 200 và pattern.
- HMAC key trùng Pi.
- giữ CRC-only và raw `0xFF` tắt, trừ build lab chủ ý.

Mỗi board cần logical node ID phù hợp. Danh tính chuẩn vẫn là toàn bộ MAC UID;
trùng node ID không làm Pi gộp hai board.

### 6.3. Build, flash và monitor với COM6

```powershell
idf.py -C simulator/esp32s3_feature_node -B build_s3_sim `
  -D SDKCONFIG=sdkconfig.s3.local build

idf.py -C simulator/esp32s3_feature_node -B build_s3_sim `
  -D SDKCONFIG=sdkconfig.s3.local -p COM6 flash monitor
```

Thoát monitor bằng `Ctrl+]`.

Log khởi động hợp lệ có dạng:

```text
Control V1 listening on UDP 8889
wievac> I (...) wievac_sim: Ready node=1 zone=1 uid=... boot=...
I (...) wievac_sim: Feature UDP 10.42.0.1:8888 (V2 182..232 bytes), control :8889, telemetry :8890
I (...) wifi:connected with WiEvac_Pi5, ...
I (...) esp_netif_handlers: sta ip: 10.42.0.x, mask: 255.255.255.0, gw: 10.42.0.1
```

`Returned from app_main()` không phải lỗi: các FreeRTOS task đã được tạo và tiếp
tục chạy.

### 6.4. Prompt UART

Monitor ESP-IDF có thể chèn log Wi-Fi lên cùng dòng với `wievac>`. Prompt không
được in liên tục khi không có dữ liệu. Nhấn Enter hoặc nhập/paste một lệnh hoàn
chỉnh rồi Enter. Nếu lệnh trả kết quả thì UART đang hoạt động dù prompt bị log
che.

Lệnh:

```text
status | start | pause | reset
mode <autonomous|controlled|hybrid>
state <normal|watch|emergency|recovery>
scenario <quiet|watch|emergency|zone_spread|static_obstruction|baseline_drift|noisy_sensor|recovery|manual>
rate <1..10>
manual <delta> <std> <sad>
noise <value>
fault loss <0..100>
fault jitter <min_ms> <max_ms>
fault clear
save | help
```

## 7. Mode, state, profile và body

### 7.1. Control mode

| Mode | Nhiệm vụ |
|---|---|
| `AUTONOMOUS` | Tự sinh/gửi theo state; không cần grant duy trì |
| `PI_CONTROLLED` | Base entitlement vẫn gửi; WATCH/EMERGENCY vượt base cần GRANT_V2 |
| `HYBRID` | Mặc định đề xuất; local/base/bootstrap chạy ngay, sustained acceleration cần grant |

Entitlement mặc định:

| State | Không grant | Có grant | TTL |
|---|---:|---:|---:|
| WARMUP/NORMAL | 1 Hz | 1 Hz | 1500 ms |
| WATCH | 1 evidence ngay/epoch, sau đó 1 Hz | tối đa 5 Hz | 350 ms |
| EMERGENCY | 2 bootstrap/300 ms rồi 1 Hz | tối đa 10 Hz | 180 ms |
| RECOVERY | 2 Hz | 2 Hz | 750 ms |

Pi có mode riêng:

- `OBSERVE_ONLY`: nhận/hiển thị, không điều phối tự động.
- `AUTOMATIC`: phân loại/pressure và cấp grant tự động.
- `MANUAL`: chỉ điều khiển do operator gửi.
- `HYBRID`: tự động trong policy, vẫn cho operator override có lease.

### 7.2. State

| State | Mô phỏng |
|---|---|
| `BOOT` | Khởi động |
| `WARMUP/CALIBRATING` | Ổn định baseline tổng hợp |
| `NORMAL` | Nền yên |
| `WATCH` | Biến động cần theo dõi |
| `EMERGENCY` | Biến động cao, latch và priority Critical |
| `RECOVERY` | Giảm dần về nền |

### 7.3. Default profile 0–8

| Giá trị | Tên/lệnh | Dữ liệu đang mô phỏng |
|---:|---|---|
| 0 | `quiet` / QUIET_BASELINE | Nền ổn định, nhiễu thấp |
| 1 | `watch` / LOCAL_WATCH | Biến động cục bộ mức theo dõi |
| 2 | `emergency` / EMERGENCY_HOTSPOT | Điểm nóng khẩn cấp tổng hợp |
| 3 | `zone_spread` / ZONE_SPREAD | Biến động xuất hiện trễ theo zone |
| 4 | `static_obstruction` | Vật cản tĩnh tổng hợp |
| 5 | `baseline_drift` | Baseline trôi chậm |
| 6 | `noisy_sensor` | Nhiễu cao có giới hạn |
| 7 | `recovery` / RECOVERY_RAMP | Giảm dần sau biến động |
| 8 | `manual` | Dùng `manual delta std sad` |

### 7.4. Body size

- `FIXED`: đúng body mặc định 150–200; Web giới hạn 150/175/200.
- `SEEDED_RANDOM`: mỗi sequence chọn xác định trong 150–200.
- `SCENARIO_DEPENDENT`: NORMAL 150, WATCH 175, EMERGENCY 200.
- Experiment Web dùng command type 14 có ACK để chọn fixed/variable thật.

## 8. Đọc `status`

Ví dụ:

```text
node=1 zone=1 mode=controlled state=watch profile=watch link=1 running=1 latch=0
wifi ssid="WiEvac_Pi5" pass_len=12 pi=10.42.0.1 connected=1 connecting=0 last_disconnect=0(unknown)
rate=5Hz scheduled=120 generated=120 sent=118 sock_err=0 queue=0/1
drop=2 stale=0 miss=0 suppress(grant=4 pause=0) rates(gen=5.00 send=4.90)Hz
feature v1 gen/send=0/0 v2 gen/sendto_ok/err/bytes=120/118/0/24426 body_bad=0/0 grant used(pkt/bytes)=118/24426 alert gen/send/retry=0/0/0
```

Diễn giải:

- `link=1`, `connected=1`: có Wi-Fi/IP; `link=3`, `connected=0`: disconnected.
- `feature v1=0/0`, `v2 generated>0`: đang dùng V2 đúng.
- Khi connected, controlled/hybrid không được im lặng hoàn toàn: NORMAL/WARMUP
  vẫn khoảng 1 Hz; WATCH/emergency hết grant vẫn fallback khoảng 1 Hz.
- `queue=0/1`: latest-wins queue có tối đa một FEATURE chờ.
- `drop`: frame cũ bị thay; `stale`: hết TTL; `miss`: lỡ deadline.
- `suppress(grant=...)`: đúng khi chưa có/hết grant.
- `sock_err`: lỗi `sendto`; tăng liên tục cần kiểm tra IP, Pi listener và bộ nhớ.
- `grant used(pkt/bytes)`: phải khớp datagram thực tế, không chỉ body.

`last_disconnect=2(auth_expire)` nghĩa là AP đã hết thời gian xác thực hoặc
password/security không khớp. Kiểm tra đúng SSID, password, WPA2, 2.4 GHz và
không dùng AP client isolation.

## 9. Test riêng ESP32-S3

### 9.1. Host wire verifier

```powershell
python simulator/esp32s3_feature_node/tools/verify_wire_contract.py
```

Kỳ vọng:

```text
PASS: V1 <BfffI>=17; V2 body/total=150/182,175/207,200/232; ...
```

V1 chỉ là compatibility fixture; active simulator phải cấu hình V2.

### 9.2. Build Unity test

```powershell
idf.py -C simulator/esp32s3_feature_node/test_apps/unit_test `
  -B build_s3_unit set-target esp32s3 build
idf.py -C simulator/esp32s3_feature_node/test_apps/unit_test `
  -B build_s3_unit -p COM6 flash monitor
```

Trong menu Unity chọn chạy tất cả test. Các test bao phủ:

- packet 17-byte compatibility và finite values;
- body/packet 150/182, 175/207, 200/232 với golden CRC;
- variable 150–200, deterministic seed, schema `SYN2`;
- CRC/HMAC/malformed rejection;
- GRANT_V2 type 13 và runtime body type 14;
- quota packet/byte, bootstrap, latch/lease;
- deadline scheduler, HEALTH và ALERT_SUMMARY.

Build test thành công không có nghĩa test trên board đã chạy; phải flash và chọn
test trong monitor.

### 9.3. Test UART không cần Pi

```text
status
scenario quiet
rate 1
status
scenario watch
rate 5
status
scenario emergency
rate 10
status
scenario manual
manual 0.8 0.3 0.2
fault loss 30
status
fault clear
pause
status
start
reset
```

Không có Wi-Fi/Pi thì `sent=0` vì socket chưa có đường đi. Nếu vẫn nối AP/Pi
nhưng không có grant, controlled/hybrid phải tiếp tục base/fallback theo bảng
entitlement; `status` có thêm dòng
`authorization base/watch/bootstrap/grant/fallback=...`.

## 10. Test riêng Raspberry Pi

### 10.1. Unit/API/Web

```bash
cd pi_controller
. .venv/bin/activate
PYTHONPATH=src pytest -q
```

Kết quả hiện tại: `28 passed`. Test gồm codec/CRC, identity UID, duplicate node
ID, alert/grant, Critical pressure, retention SQLite, auth/RBAC/CSRF, WebSocket
latest-wins, discovery, cleanup, event-loop lag và experiment control thật.

### 10.2. Kiểm tra service không cần S3

```bash
curl http://127.0.0.1:8000/api/v1/health
sudo journalctl -u wievac-pi --since '10 minutes ago'
sqlite3 /var/lib/wievac-pi/wievac.sqlite3 '.tables'
```

`/api/v1/system` yêu cầu login cookie. `/api/v1/health` công khai để health
check. Mutation yêu cầu admin + CSRF.

## 11. Test toàn hệ thống

Thực hiện theo thứ tự:

1. Bật hotspot Pi và controller.
2. Flash simulator S3.
3. Xác nhận S3 có IP `10.42.0.x`, gateway/Pi `10.42.0.1`.
4. Mở `http://10.42.0.1:8000`, đăng nhập.
5. Kiểm tra node xuất hiện bằng full UID, đúng IP/node/zone/boot ID.
6. Chuyển Pi mode phù hợp và chạy các case dưới đây.

### Case A — Kết nối và telemetry

- S3: `status` phải có `connected=1`, `link=1`.
- Pi: node ONLINE; HEALTH/HELLO cập nhật.
- Sai: `auth_expire`, không có IP, node OFFLINE.

### Case B — Fixed 150/175/200

Tạo ba experiment ngắn, lần lượt chọn body 150, 175, 200. Kỳ vọng dashboard:

| Body | Total UDP |
|---:|---:|
| 150 | 182 |
| 175 | 207 |
| 200 | 232 |

Result phải có `observed_body_lengths` tương ứng. Export JSON để lưu kết quả.

### Case C — Variable

Chọn `variable`, rate 5 Hz, 10–30 giây. Mọi body phải nằm 150–200 và total
182–232; phải quan sát nhiều hơn một kích thước trong đủ số mẫu.

### Case D — ALERT → GRANT → ACK → sustained FEATURE

1. Đặt node mode `controlled` hoặc `hybrid`.
2. Chọn emergency.
3. S3 được phép tối đa 2 bootstrap FEATURE trong 300 ms và gửi ALERT_SUMMARY.
4. Pi cấp GRANT_V2, S3 ACK.
5. FEATURE tiếp tục tới đúng packet/byte/rate/time quota.
6. Hết grant, node hạ về fallback 1 Hz; suppression rate/quota có thể tăng nhưng
   FEATURE không chờ vô hạn và node không im lặng.

### Case E — Latest-wins và stale drop

Tạm ngắt Pi hoặc grant trong khi rate cao. Queue S3 không vượt cấu hình (mặc
định 1); `drop` tăng do frame mới thay frame cũ. Frame quá TTL làm `stale` tăng.
Không được gửi lại frame cũ để giả tần số.

### Case F — Fault injection

Experiment chọn `loss_percent=30` hoặc dùng UART. Kỳ vọng sequence gap/drop tăng
nhưng task không crash, queue vẫn bounded. Sau test dùng `fault clear`.

### Case G — Duplicate logical ID

Flash hai S3 cùng node ID nhưng MAC khác. Dashboard phải có hai UID riêng và
cảnh báo duplicate logical node ID; không được gộp packet.

### Case H — Discovery node chưa biết

Khi registry chưa có node, bấm `Zones → Mở discovery epoch`. Pi broadcast control
đã xác thực đến `10.42.0.255:8889`; S3 chọn hash slot theo UID/epoch và trả
DISCOVERY_RESPONSE. Retry epoch sau nếu collision/mất UDP.

### Case I — Pressure

Dùng nhiều simulator/load generator để tăng ingest. Pressure có dwell/hysteresis.
Ở Critical, node Critical vẫn nhận grant tối thiểu cấu hình; node thấp hơn bị
giảm trước. Chỉ số này là áp lực phần mềm Pi, không chứng minh collision RF.

## 12. Packet capture

Trên Pi:

```bash
sudo tcpdump -ni wlan0 \
  'udp port 8888 or udp port 8889 or udp port 8890' -w /tmp/wievac.pcap
```

Hoặc xem nhanh:

```bash
sudo tcpdump -ni wlan0 -vv -X 'udp port 8888 or udp port 8889 or udp port 8890'
```

Kiểm tra UDP length và chiều IP. Payload FEATURE phải 182–232 byte; `tcpdump`
có thể hiển thị thêm độ dài UDP/IP header, không nhầm với payload ứng dụng.

## 13. Dashboard

- Overview: mode, pressure, node/state, throughput, drop, alert/grant.
- Nodes/Node detail: UID, boot, sequence, schema, sample count, body/total,
  chart feature và command timeline.
- Zones: tổng hợp theo zone và discovery.
- Network: PPS/BPS, queue, loop lag, pressure history; không suy diễn RF.
- Control: mode lease, node command, manual GRANT_V2, ACK/reject/timeout.
- Experiments: node, scenario, duration, rate, body policy, loss, progress,
  result và export JSON.

Lệnh nguy hiểm cần checkbox xác nhận và lý do audit. Mode override tự hết lease.
WebSocket dùng queue latest-wins để client chậm không chặn controller.

## 14. Khắc phục lỗi

### `Target esp32s3 ... not consistent with target esp32 in environment`

```powershell
Remove-Item Env:IDF_TARGET -ErrorAction SilentlyContinue
```

Sau đó dùng build directory S3 riêng và chạy lại `set-target esp32s3`.

### `link=3`, `connected=0`, `auth_expire`

- đối chiếu SSID từng ký tự và `pass_len`;
- dùng WPA2-PSK, password ≥8 ký tự;
- bật 2.4 GHz/band `bg`;
- xác nhận hotspot không đổi password/BSSID liên tục;
- xem `journalctl`/`nmcli` trên Pi;
- đặt S3 gần Pi để loại trừ RSSI thấp.

### Node có Wi-Fi nhưng Pi không thấy

- xác nhận S3 IP cùng `10.42.0.0/24`;
- `ping 10.42.0.1` từ client khác;
- kiểm tra Pi đang listen UDP 8888/8890;
- kiểm tra firewall và Pi IPv4 trong menuconfig;
- dùng `tcpdump` để xác định packet có đến Pi.

### `sent=0`

- AUTONOMOUS: kiểm tra socket/IP/Wi-Fi.
- CONTROLLED/HYBRID: kiểm tra Pi mode, ALERT/GRANT/ACK và `suppress(grant)`.
- Queue đầy không có nghĩa lỗi heap; latest-wins cố ý giữ chỉ frame mới nhất.

### Cảnh báo build `safe.directory` hoặc `ESP_ROM_ELF_DIR`

Nếu cuối log có `Project build complete` và binary được tạo thì build firmware
đã thành công; cảnh báo này chỉ ảnh hưởng version/GDB metadata trong môi trường
sandbox. Trong ESP-IDF PowerShell chuẩn, chạy `export.ps1` để nạp đủ tool env.

## 15. Kết quả xác minh hiện tại và phần chưa chạy

| Hạng mục | Kết quả |
|---|---|
| Host wire verifier/golden CRC | PASS |
| Pi pytest | PASS, 28 test |
| Simulator target esp32s3 | BUILD PASS, binary `0xb91c0`, còn 28% |
| Unity test app target esp32s3 | BUILD PASS, binary `0x36350`, còn 79% |
| ESP32 Classic | Không hỗ trợ; CMake có guard S3-only |
| `main/` CSI firmware | Không sửa, không build trong nhiệm vụ này |

Chưa thể thực hiện trong môi trường hiện tại:

- flash/chạy Unity trên board ESP32-S3;
- test UART bằng board thật;
- AP Pi 5 + S3 end-to-end và packet capture RF thật;
- multi-node/duplicate UID thực tế;
- tải dài hạn, reboot/power-loss, nhiệt và RSSI yếu.

Các mục trên là test phần cứng bắt buộc trước khi dùng kết quả cho trình diễn
hoặc đánh giá hệ thống.

## 16. Phụ lục hậu kiểm corrective prompt — 2026-07-31

### 16.1. Kiểm tra contract mới

- Byte 14..15 của FEATURE header phải là `01 00`: một body trong datagram,
  không phải schema revision.
- Offset 10 trong SYN2 là `synthetic_value_count`: body 150/175/200 tương ứng
  55/67/80 giá trị; body lẻ có trailer 1 byte.
- Full fixture gồm toàn bộ input, summary, CRC, SHA-256 và hex nằm tại
  `simulator/esp32s3_feature_node/tools/protocol_golden_fixtures.json`.
- CRC fixture mới: `0x0d5c7e56`, `0x915c2d1d`, `0x09e93594`.
- `delta/std/SAD` được tái tính từ chính int16 series, tolerance validator
  `1e-4`; sửa một sample rồi tính lại CRC vẫn bị coherence validator từ chối.

Chi tiết mọi offset FEATURE/SYN2/telemetry/control type 1–14 nằm trong
`pi_controller/PROTOCOL.md`. ERROR_STATUS type 5 hiện chưa có payload codec nên
không được coi là hỗ trợ.

### 16.2. Test entitlement không Pi grant

Giữ S3 nối Wi-Fi, để Pi ở OBSERVE_ONLY hoặc không gửi grant, rồi lần lượt:

```text
mode hybrid
state normal
status
state watch
status
state emergency
status
state recovery
status
```

Kỳ vọng: NORMAL khoảng 1 Hz; WATCH có một evidence ngay rồi 1 Hz; EMERGENCY có
tối đa hai bootstrap trong 300 ms rồi 1 Hz; RECOVERY khoảng 2 Hz. Dòng
`authorization base/watch/bootstrap/grant/fallback` tách từng loại. Khi Pi cấp
grant hợp lệ, WATCH có thể lên 5 Hz và EMERGENCY có thể lên 10 Hz; hết quota/
duration lại về 1 Hz, không tự đổi state.

### 16.3. Test experiment transaction

Trên Web, chạy một experiment ngắn và quan sát state:

```text
PREPARING → RUNNING → CLEANING_UP → COMPLETED
```

Nhấn Stop phải đi qua `CANCELLING` rồi vẫn cleanup. Tắt S3 hoặc làm mất ACK khi
setup/cleanup phải cho `FAILED` hoặc `COMPLETED_DIRTY`, hiển thị `dirty_nodes`
và nút **Retry cleanup**. Sau mọi đường đi, kiểm tra `fault loss=0`, body/rate/
scenario/state/mode đã khôi phục, node running và grant experiment đã hết.

### 16.4. Ý nghĩa latency/pressure trên Dashboard

Latency chỉ gồm phép đo cùng clock, đơn vị ms: Pi UDP parse,
ingress→registry/analysis, Web publish, ACK RTT, và interarrival/jitter tại Pi.
`node_to_pi_one_way=null` là cố ý vì hai monotonic clock chưa đồng bộ. Timing S3
generation lateness/deadline nằm trong HEALTH/status riêng.

Pressure hiển thị riêng ingress, queue/storage/Web, S3 quality/reconnect/RSSI,
control/ACK, runtime CPU/RSS/loop-lag. Nó là áp lực phần mềm, không phải phép đo
RF. Entry/exit dwell khác nhau để tránh rung mức; Critical vẫn phục vụ node
Critical với grant tối thiểu.

### 16.5. Lệnh và kết quả xác minh development

Môi trường: Windows PowerShell, ESP-IDF 5.2.7, Python 3.12.3, target
`esp32s3`. Nếu `python` của Windows Store lỗi, dùng executable trong ESP-IDF:

```powershell
$env:PYTHONPATH='pi_controller/src'
C:\Espressif\tools\python\v5.2.7\venv\Scripts\python.exe `
  -m pytest pi_controller/tests -q
C:\Espressif\tools\python\v5.2.7\venv\Scripts\python.exe `
  simulator/esp32s3_feature_node/tools/verify_wire_contract.py

C:\Espressif\tools\python\v5.2.7\venv\Scripts\python.exe `
  C:\esp\v5.2.7\esp-idf\tools\idf.py `
  -C simulator/esp32s3_feature_node -B build_s3_hardened build

C:\Espressif\tools\python\v5.2.7\venv\Scripts\python.exe `
  C:\esp\v5.2.7\esp-idf\tools\idf.py `
  -C simulator/esp32s3_feature_node/test_apps/unit_test `
  -B build_s3_unit_hardened build
```

Kết quả đã ghi nhận: `28 passed`; wire verifier PASS; simulator BUILD PASS
`0xb91c0`; Unity app BUILD PASS `0x36350`. Unity test chưa chạy trên board.
`main/app_main.c` giữ SHA-256
`99D9AD3C902815F174AB34D2C80319D6C6C5E84055DB1AA5DAFC504E2A9E6A21`;
không sửa/build/flash `main/`.
