# LogicProject — WiEvac ESP32-S3 synthetic simulator và Raspberry Pi 5

Cập nhật: 31/07/2026.

## 1. Phạm vi logic

Implementation đang hoạt động gồm:

- `simulator/esp32s3_feature_node/`: firmware ESP32-S3 sinh FEATURE tổng hợp.
- `pi_controller/`: controller, orchestrator, REST/WebSocket và dashboard Pi 5.
- UDP FEATURE 8888, control 8889 và telemetry 8890.

Simulator chạy trên board ESP32-S3 thật nhưng không bật capture CSI, không đọc
I/Q, không chạy pipeline CSI/DSP và không đưa ra kết luận đám đông vật lý. Thư
mục `main/` là code có sẵn ngoài phạm vi; nhiệm vụ này không sửa hoặc build nó.
ESP32 Classic không còn là target được hỗ trợ.

## 2. Sơ đồ luồng

```mermaid
flowchart LR
    G[Synthetic scenario generator] --> B[SYN2 body builder\n150..200 B]
    B --> S[Absolute-deadline scheduler]
    S --> Q[Latest-wins FEATURE queue]
    Q -->|UDP 8888\n182..232 B| I[Pi ingress + codec]
    H[HELLO / HEALTH / ALERT / ACK] -->|UDP 8890| I
    I --> R[UID registry + lifecycle]
    R --> O[Pressure-aware orchestrator]
    O -->|CONTROL / GRANT_V2\nUDP 8889| C[S3 authenticated decoder]
    C --> A[ACK + idempotent side effect]
    R --> DB[Bounded SQLite writer]
    R --> API[REST + WebSocket]
    API --> WEB[Local Vietnamese dashboard]
```

## 3. Cấu trúc source

### 3.1. Firmware S3

| Module | Trách nhiệm |
|---|---|
| `app_main.c` | Wiring, scheduler và tạo task |
| `sim_config.*` | Kconfig → cấu hình đã validate |
| `sim_generator.*` | Sinh delta/std/SAD xác định theo seed/profile |
| `sim_generator_control.*` | Mailbox cập nhật generator bounded |
| `sim_scenario.*` | Mode/state/profile/rate/lease/grant/bootstrap |
| `sim_feature.*` | Body `SYN2`, chọn kích thước và FEATURE V2 codec |
| `sim_protocol.*` | Serialize/parse LE, CRC32, HMAC |
| `sim_transport.*` | Wi-Fi, socket, bounded queues, TX owner, fault |
| `sim_control.*` | UDP 8889, replay/idempotence, ACK, discovery |
| `sim_health.*` | Counter, HEALTH và ALERT_SUMMARY |
| `sim_uart.*` | CLI lab |

Không module nào thu CSI. Tên compatibility `csi_feature_packet_t` chỉ là struct
17-byte cũ dùng làm ba giá trị đầu vào tổng hợp; nó không biến dữ liệu thành CSI.

### 3.2. Pi

| Module | Trách nhiệm |
|---|---|
| `config.py` | YAML/env defaults và validation |
| `protocol/codec.py` | FEATURE/control/telemetry wire codec |
| `registry.py` | Full UID, source/boot binding, sequence/lifecycle |
| `service.py` | UDP ingress, dispatch, orchestration, pressure, cleanup |
| `storage.py` | SQLite writer queue và retention |
| `auth.py` | PBKDF2 user store và HMAC session |
| `api.py` | REST, WebSocket, RBAC, CSRF |
| `web/static/*` | Dashboard cục bộ, không CDN |
| `deploy/*` | Installer và systemd service |

## 4. Synthetic FEATURE body V2

### 4.1. Hợp đồng kích thước

```text
original synthetic body = 150..200 byte
FEATURE V2 header       = 32 byte
UDP application payload = 182..232 byte
```

Golden cases:

| Body | Total | CRC32 fixture |
|---:|---:|---:|
| 150 | 182 | `0x0d5c7e56` |
| 175 | 207 | `0x915c2d1d` |
| 200 | 232 | `0x09e93594` |

### 4.2. Schema `STRUCTURED_SYNTHETIC_BODY_V2`

Encoding ID active là 2. Header body 40 byte:

| Offset | Kiểu | Nội dung |
|---:|---|---|
| 0 | u32 | magic `SYN2` (`0x324e5953`) |
| 4 | u8 | schema version = 2 |
| 5 | u8 | flags, bit 0 = synthetic |
| 6 | u8 | profile |
| 7 | u8 | state |
| 8 | u16 | declared body length |
| 10 | u16 | `synthetic_value_count` (số giá trị int16 trong body) |
| 12 | u32 | configurable deterministic seed |
| 16 | u32 | synthetic timestamp |
| 20 | f32 | delta_amp |
| 24 | f32 | std_dev |
| 28 | f32 | sad_value |
| 32 | f32 | noise scale |
| 36 | u8 | sample format = signed int16 LE |
| 37 | u8 | trailer count 0 hoặc 1 |
| 38 | u16 | reserved = 0 |
| 40.. | int16[] | deterministic synthetic samples |
| cuối | u8? | deterministic trailer cho body lẻ |

Series được tạo bằng hàm mixing 32-bit từ seed/timestamp/profile/state/index.
Sau khi sinh series, firmware tái tính range/4096, population std/2048 và mean
absolute adjacent difference/2048 rồi ghi delta/std/SAD. Validator C/Python
tái tính với tolerance `1e-4`. Không có byte chưa khởi tạo.

Encoding ID 1 cũ chỉ được Pi đọc để tương thích lịch sử; firmware active phát ID
2. Encoding không biết bị reject, không được chuyển cho classifier.

### 4.3. Pattern

- FIXED: dùng exact length.
- SEEDED_RANDOM: `150 + mix(seed XOR sequence) mod 51`.
- SCENARIO_DEPENDENT: normal 150, watch 175, emergency 200.
- Command 14 cho Pi đổi fixed/variable trong experiment và nhận ACK.

## 5. FEATURE V2 header

Header 32 byte, little-endian, serialize từng trường:

| Offset | Nội dung |
|---:|---|
| 0 | magic `WFV2` |
| 4 | version = 2 |
| 5 | message type |
| 6 | flags |
| 7 | header length = 32 |
| 8 | total length |
| 10 | node ID |
| 11 | encoding ID = 2 |
| 12 | zone ID |
| 14 | `sample_count` u16 = 1 (unbatched) |
| 16 | sequence |
| 20 | timestamp |
| 24 | node boot ID |
| 28 | CRC32 toàn frame với field CRC bằng 0 |

Pi kiểm tra magic/version/header/length/body range/CRC/schema/reserved/finite
float trước khi tạo observation.

## 6. Scheduler, queue và transport S3

Scheduler dùng monotonic microseconds và deadline tuyệt đối. Khi trễ nhiều tick,
nó ghi missed ticks rồi nhảy tới deadline kế tiếp; không catch-up burst.

Mỗi frame có `generated_at`, deadline và `expire_at`. Trước TX, frame hết TTL bị
drop. Các queue đều hữu hạn:

- P0 ACK/ALERT (ERROR_STATUS hiện chưa có codec): ưu tiên cao nhất.
- FEATURE: mặc định length 1, `xQueueOverwrite`, giữ frame mới nhất.
- Telemetry: coalesce theo loại; P2 bị bỏ trước khi ảnh hưởng P0/FEATURE.

Một TX task sở hữu socket send. Không malloc theo packet trong scheduler/TX.
`sendto` có timeout và kiểm tra lỗi. Quota grant chỉ trừ theo **actual total
datagram bytes**; nếu send thất bại quota được refund.

## 7. Mode, state và grant

Node mode:

- AUTONOMOUS: gửi theo state không cần sustained grant.
- PI_CONTROLLED: base entitlement luôn hoạt động; chỉ sustained acceleration
  của WATCH/EMERGENCY mới cần grant.
- HYBRID (mặc định đề xuất): local scenario và base/bootstrap hoạt động ngay;
  sustained WATCH/EMERGENCY tăng tốc mới cần grant.

Entitlement: WARMUP/NORMAL 1 Hz TTL 1500 ms; WATCH có một evidence ngay mỗi
epoch rồi fallback 1 Hz, grant tối đa 5 Hz, TTL 350 ms; EMERGENCY bootstrap 2
packet/300 ms/cap 10 Hz rồi fallback 1 Hz, grant tối đa 10 Hz, TTL 180 ms;
RECOVERY 2 Hz grant-free, TTL 750 ms. Hết grant chỉ hạ về fallback, không làm
node im lặng và không đổi operational state.

State tách với link state. Emergency được latch; mất Pi/hết lease không tự về
NORMAL. Khi chuyển mới vào emergency:

1. tạo một emergency epoch;
2. cho tối đa 2 bootstrap FEATURE;
3. chỉ trong 300 ms và tối đa 10 Hz;
4. phát ALERT_SUMMARY theo hash slot + bounded retry;
5. chờ GRANT_V2 cho luồng duy trì.

Repeated alert/command không refill bootstrap. FEATURE không được giữ vô hạn chờ
grant: latest-wins thay frame cũ và TTL loại frame stale.

GRANT_V2 payload 20 byte:

```text
grant_id u32
max_packets u32
max_bytes u32
duration_ms u32
max_rate_x100 u16
flags u16 (replace)
```

Grant hết khi chạm bất kỳ packet quota, byte quota, duration hoặc rate limit.
Grant thay thế được validate; command type 13 được decoder chấp nhận.

## 8. Control, ACK và discovery

Control header 34 byte có version, target, controller boot ID, sequence,
TTL/lease, CRC32 và HMAC tag tùy cấu hình. Product configuration yêu cầu HMAC.
CRC-only và raw `0xFF` chỉ tồn tại dưới option lab explicit, mặc định tắt.

Decoder thực hiện:

1. bounds/magic/version/type;
2. CRC;
3. HMAC;
4. target/source/lease/replay;
5. idempotence;
6. side effect;
7. ACK cùng controller boot ID + command sequence.

Command chính:

| Type | Chức năng |
|---:|---|
| 1–4 | mode/state/scenario/rate |
| 5 | profile params |
| 6–8 | start/pause/reset |
| 9 | legacy grant compatibility |
| 10 | discovery window |
| 11 | bounded fault profile |
| 12 | ping |
| 13 | GRANT_V2 |
| 14 | FEATURE body fixed/variable |

Discovery không phụ thuộc registry. Pi broadcast một epoch đến zone; S3 chọn
slot hash từ full UID + epoch và reply. Collision/mất UDP chỉ được giảm xác suất,
không tuyên bố loại bỏ tuyệt đối.

## 9. Pi identity và ingest

Danh tính chuẩn là full 6-byte MAC UID từ HELLO/telemetry. Key registry là UID,
không phải node ID hoặc IP.

FEATURE đến trước HELLO được giữ trong orphan buffer có capacity/TTL. Nó chỉ merge
sau khi source/boot được map sang UID. Hai UID trùng node ID vẫn là hai node và
nhận warning. ACK phải khớp command sequence, controller boot, target UID và
source IP đã bind.

Lifecycle: ONLINE → STALE → OFFLINE theo monotonic last seen. Boot ID đổi làm
pending command/grant cũ hết hiệu lực.

## 10. Orchestration và pressure

Pi nhận ALERT, xác định priority và cấp grant. Alert severity 2 maps
EMERGENCY/Critical. Policy rate mục tiêu có thể tới 10 Hz.

Pressure tách dimension: ingress PPS/BPS và FEATURE/telemetry; parser/drop/
sequence quality; queue ingress/storage/Web; S3 socket/queue/stale/deadline/
reconnect/RSSI; alert/grant/ACK RTT; event-loop lag; process CPU/RSS. Threshold,
entry dwell và exit dwell đều cấu hình được.

Tăng lên Critical ngay; giảm level phải qua dwell/hysteresis. Ở Critical, node
Critical vẫn có `critical_min_rate_x100`; node priority thấp bị giảm trước.
Chỉ số này không đo RF collision.

AUTOMATIC cấp theo policy; MANUAL chỉ gửi operator command; HYBRID kết hợp;
OBSERVE_ONLY không tự điều khiển. Manual override có lease và tự quay về mode
trước. Semaphore giới hạn số control đồng thời.

Housekeeping dọn:

- orphan hết TTL;
- pending command hết retention hoặc sai boot;
- grant hết duration;
- alert quá timeout;
- manual override hết lease.

## 11. Experiment

Một run bounded có:

- danh sách UID;
- scenario;
- duration tối đa cấu hình;
- expected rate 1–10 Hz;
- body 150/175/200/variable;
- loss 0–100%;
- progress/state/result.

Run là transaction PREPARING → RUNNING → CANCELLING/CLEANING_UP → COMPLETED,
COMPLETED_DIRTY hoặc FAILED. Trước setup, Pi snapshot cấu hình Pi-confirmed gần
nhất (thiếu thì dùng observed safe default và ghi nguồn), rồi gửi:

1. SET_FEATURE_BODY (14);
2. SET_FAULTS (11);
3. SET_SCENARIO (3);
4. SET_RATE (4).

Mỗi bước phải ACK status 0. `finally` luôn clear fault, khôi phục body/rate/
scenario/state/mode, START và xóa grant/alert tạm. ACK loss hoặc reboot làm run
FAILED/COMPLETED_DIRTY với danh sách lỗi/node; Web/API có `Retry cleanup`.
Experiment journal được lưu trong SQLite; nếu Pi restart giữa run, lần khởi
động sau đánh dấu run `COMPLETED_DIRTY` để operator cleanup lại sau khi node
được discover.

## 12. REST, WebSocket và dashboard

REST cung cấp health, system, network, nodes, node series, zones, commands,
events, scenarios, experiments và mutation control/grant/discovery.

Security:

- PBKDF2 password store, không có default password;
- session HMAC, cookie HttpOnly/SameSite;
- RBAC admin/user;
- mọi mutation admin yêu cầu CSRF token;
- lý do audit và confirm cho lệnh nguy hiểm.

WebSocket `/ws/live` yêu cầu session. Mỗi client có queue nhỏ latest-wins; client
chậm làm tăng `web_queue_drops`, không chặn event loop. Snapshot gồm node,
authorization/effective rate, entitlement counters, pressure dimensions,
queues, latency, commands, events, zones và experiments. Latency chỉ trừ timestamp
cùng clock: UDP parse, ingress→registry/analysis, Web publish, ACK RTT,
interarrival/jitter. Node monotonic không bị trừ trực tiếp với Pi monotonic.

SQLite có một writer task, queue hữu hạn, retention days và export phân trang.
Storage chậm/drop được phản ánh trong pressure/counter.

## 13. Cấu hình và ưu tiên

```text
compiled safe defaults
→ Kconfig (S3) / YAML (Pi)
→ environment secret overlay
→ validated runtime command có lease
```

SSID, Pi IP, ports, UID/node/zone, HMAC và timeout phải nhất quán. Secret không
được log. Low-latency Wi-Fi dùng `WIFI_PS_NONE` trong watch/emergency theo cấu
hình; không bật power-save tùy ý khi chưa đo ảnh hưởng.

## 14. Test và invariants

Đã chạy trong môi trường development:

- Python protocol/API/orchestration/storage/Web: 28 passed.
- Host wire verifier: pass.
- ESP32-S3 simulator build: pass, binary `0xb91c0`.
- ESP32-S3 Unity app build: pass, binary `0x36350`.
- CMake simulator có guard target khác `esp32s3`.
- `main/` không được build.

Unity source kiểm tra golden sizes/CRC, deterministic samples, malformed/HMAC,
grant accounting, bootstrap, latch, scheduler, health/alert và body runtime.
Binary test đã build nhưng chưa flash/chạy vì môi trường không có board.

## 15. Giới hạn và rủi ro còn lại

- UDP không đảm bảo delivery; ACK/retry chỉ áp dụng control, không biến UDP thành
  reliable transport.
- Discovery hash slot chỉ giảm collision.
- Software pressure không đại diện RF congestion.
- Chưa test Pi/S3 vật lý, packet capture, multi-node, RSSI yếu, reboot/power loss
  và soak dài hạn trong môi trường hiện tại.
- Synthetic values chỉ kiểm thử orchestration; không dùng để suy luận người thật.
- Code có sẵn trong `main/` không thuộc hệ thống được mô tả và không được nhiệm
  vụ này xác nhận.

## 16. Post-audit correction verification — 2026-07-31

Môi trường kiểm tra: Windows PowerShell, ESP-IDF 5.2.7, target duy nhất
`esp32s3`, Python 3.12.3 trong ESP-IDF venv. `main/app_main.c` trước và sau có
SHA-256
`99D9AD3C902815F174AB34D2C80319D6C6C5E84055DB1AA5DAFC504E2A9E6A21`;
không build/flash `main/`.

Các lệnh đã chạy:

```powershell
$env:PYTHONPATH='pi_controller/src'
C:\Espressif\tools\python\v5.2.7\venv\Scripts\python.exe -m pytest pi_controller/tests -q
C:\Espressif\tools\python\v5.2.7\venv\Scripts\python.exe simulator/esp32s3_feature_node/tools/verify_wire_contract.py

C:\Espressif\tools\python\v5.2.7\venv\Scripts\python.exe `
  C:\esp\v5.2.7\esp-idf\tools\idf.py `
  -C simulator/esp32s3_feature_node -B build_s3_hardened build

C:\Espressif\tools\python\v5.2.7\venv\Scripts\python.exe `
  C:\esp\v5.2.7\esp-idf\tools\idf.py `
  -C simulator/esp32s3_feature_node/test_apps/unit_test `
  -B build_s3_unit_hardened build
```

Kết quả: `28 passed`; host wire verifier PASS; firmware build PASS
(`0xb91c0`, còn 28% partition); Unity test app build PASS (`0x36350`, còn 79%).
Unity binary mới chỉ được build, chưa flash/chạy test menu. Chưa chạy packet
capture, Pi 5 thật, board S3 thật, nhiều node, weak-RSSI/reconnect, reboot/
power-loss, soak và browser E2E; đây là các kiểm tra hardware/integration còn
lại, không được suy diễn là đã pass.
