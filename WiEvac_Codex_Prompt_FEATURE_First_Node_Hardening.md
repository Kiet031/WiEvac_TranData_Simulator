# PROMPT BỔ SUNG CHO CODEX — FEATURE-FIRST REAL-TIME HARDENING

Đặt file này tại thư mục gốc repository WiEvac, cạnh:

```text
AGENTS.md
WiEvac_Codex_Prompt_Hardware_Simulator.md
WiEvac_Hardware_Simulator_Plan.md
```

Sau đó yêu cầu Codex đọc cả ba file. Đây là prompt bổ sung để audit và sửa
firmware node mô phỏng đã được tạo trước đó. Nếu có nội dung xung đột, các quy
tắc trong file này được ưu tiên đối với scheduler, queue, transport, telemetry
và cấu hình thời gian thực.

---

## BẮT ĐẦU PROMPT

Bạn là kỹ sư firmware ESP-IDF chịu trách nhiệm hardening firmware node mô phỏng
WiEvac chạy trên ESP32 Classic và ESP32-S3.

Hãy đọc:

```text
AGENTS.md
WiEvac_Codex_Prompt_Hardware_Simulator.md
WiEvac_Hardware_Simulator_Plan.md
simulator/esp32_feature_node/
```

Mục tiêu của lần sửa này là bảo đảm gói CSI feature 17 byte luôn được tạo và
gửi với độ trễ thấp nhất có thể, không bị HELLO, HEALTH, DISCOVERY, fault
injection hoặc ACK flood làm nghẽn lâu. Firmware phải sẵn sàng tích hợp với
controller Raspberry Pi ở giai đoạn sau, nhưng nhiệm vụ này chỉ được sửa code
phần cứng node ESP32/ESP32-S3.

Không chỉ viết kế hoạch hoặc skeleton. Hãy audit code hiện có, triển khai thay
đổi, build, test và cập nhật tài liệu.

======================================================================
I. PHẠM VI VÀ CÁC ĐIỀU CẤM
======================================================================

Được phép sửa:

```text
simulator/esp32_feature_node/
```

và tài liệu trực tiếp mô tả firmware simulator.

Không được:

- Sửa `pi_v5_ai_core.py` hoặc tạo controller/Web UI/service cho Pi.
- Sửa firmware CSI/DSP thật trong `main/app_main.c`.
- Thay đổi thuật toán Median, Dual EMA, Welford, SAD hoặc AI hiện có.
- Thay đổi feature datagram 17 byte.
- Đưa zone, sequence, CRC, header hoặc HMAC vào feature datagram.
- Dùng heap allocation theo từng packet sau giai đoạn khởi tạo.
- Dùng queue không giới hạn, retry vô hạn hoặc delay dài trong sender.
- Tuyên bố Wi-Fi/UDP là hard real-time, không mất gói hoặc collision-free.
- Ghi SSID, mật khẩu hay HMAC key thật vào source hoặc file mặc định được commit.

Trước khi sửa:

1. Chạy `git status` và giữ nguyên thay đổi không liên quan của người dùng.
2. Đọc toàn bộ module simulator hiện tại, đặc biệt:
   - `app_main.c`
   - `sim_transport.c/.h`
   - `sim_health.c/.h`
   - `sim_control.c/.h`
   - `sim_scenario.c/.h`
   - `sim_config.c/.h`
   - `sim_packet.h`
   - `main/Kconfig.projbuild`
3. Lập bảng ngắn về:
   - task đang tồn tại;
   - task priority và core affinity nếu có;
   - queue, queue length và drop policy;
   - socket nào được task nào sở hữu;
   - nơi gọi `sendto()`;
   - lock/mutex bao quanh network path;
   - nơi đang dùng `vTaskDelay`, timer hoặc timestamp;
   - Wi-Fi power-save hiện tại.
4. Chỉ sau audit mới sửa code. Nếu code đã đúng một yêu cầu, giữ nguyên và thêm
   test/chứng cứ thay vì viết lại không cần thiết.

======================================================================
II. CONTRACT FEATURE BẤT BIẾN
======================================================================

Feature uplink tiếp tục là:

```c
typedef struct __attribute__((packed)) {
    uint8_t  node_id;
    float    delta_amp;
    float    std_dev;
    float    sad_value;
    uint32_t timestamp;
} csi_feature_packet_t;
```

Yêu cầu bắt buộc:

```text
UDP destination: 10.42.0.1:8888 mặc định
UDP payload:      đúng 17 byte
Wire format:      <BfffI, little-endian
timestamp:        thời điểm tạo feature, không phải thời điểm retry
```

Phải có compile-time assertion và golden-byte test. Mọi thay đổi trong nhiệm vụ
này không được làm thay đổi 17 byte trên wire.

FEATURE ở đây là ba feature cuối sau xử lý CSI. Simulator chỉ tạo stimulus giả;
không được tuyên bố nó là CSI vật lý hoặc số người thật.

======================================================================
III. INVARIANT FEATURE-FIRST
======================================================================

Phải bảo đảm các invariant sau:

1. Feature generator chạy độc lập với telemetry, control receive và network
   reconnect.
2. HELLO, HEALTH, DISCOVERY hoặc ACK không được làm feature generator chờ.
3. Một radio Wi-Fi chỉ phát được từng frame nối tiếp; firmware không được tuyên
   bố gửi đồng thời. Thay vào đó phải giảm thời gian chờ bằng deadline và ưu
   tiên.
4. Dữ liệu mới nhất quan trọng hơn gửi đủ backlog cũ.
5. Không được gửi bù một chuỗi feature cũ sau khi mạng phục hồi.
6. Feature quá TTL phải bị loại trước `sendto()`.
7. Telemetry cũ phải được coalesce/replace, không tích lũy thành backlog.
8. Control receive và apply state/grant phải nhanh; outbound ACK không được tạo
   starvation cho feature.
9. Mất Pi, socket đầy hoặc Wi-Fi reconnect không được làm dừng cadence tạo
   feature nội bộ.
10. Khi không có grant ở chế độ yêu cầu grant, feature không được phát lên
    mạng, nhưng generator và counter vẫn có thể tiếp tục để quan sát trạng thái.
11. Emergency latch không tự bị xóa khi lease hoặc kết nối Pi hết hạn.
12. Không giữ mutex/network lock trong khi generate feature, tạo HEALTH, encode
    HMAC/CRC hoặc log.

======================================================================
IV. KIẾN TRÚC TASK VÀ QUYỀN SỞ HỮU
======================================================================

Tách tối thiểu các trách nhiệm logic sau, có thể bằng task riêng hoặc module
riêng nếu code hiện tại đã có kiến trúc tương đương:

```text
feature_scheduler/generator
control_rx
tx_arbiter
health/telemetry_snapshot
Wi-Fi reconnect manager
UART CLI
```

Quy tắc:

- Feature scheduler chỉ tạo feature và publish snapshot/queue không blocking.
- Control RX chỉ parse/validate/apply command và enqueue ACK/ERROR bounded.
- HEALTH chỉ chụp snapshot counter; không được khóa feature path lâu.
- Chỉ `tx_arbiter` quyết định thứ tự uplink hoặc phải có một cơ chế tương đương
  chứng minh được thứ tự ưu tiên.
- Socket feature, telemetry và control RX phải có ownership rõ ràng.
- Không để nhiều task cùng gọi một socket mà không có contract thread-safety rõ.
- Task priority phải được định nghĩa tập trung, có comment lý do và phải thấp
  hơn các task hệ thống Wi-Fi/TCP-IP quan trọng của ESP-IDF.
- Không hard-code task priority rải rác.
- Nếu dùng core affinity, phải build được trên cả ESP32 Classic và ESP32-S3 và
  giải thích tại sao. Không bắt buộc pin core nếu không có chứng cứ cần thiết.

======================================================================
V. SCHEDULER TUYỆT ĐỐI VÀ CADENCE
======================================================================

Rate mặc định trên mỗi node:

| State | Rate | Period |
| --- | ---: | ---: |
| WARMUP | 1 Hz | 1000 ms |
| NORMAL | 1 Hz | 1000 ms |
| WATCH | 5 Hz | 200 ms |
| EMERGENCY | 10 Hz | 100 ms |
| RECOVERY | 2 Hz | 500 ms |
| PAUSE | 0 Hz | không tạo feature |

Các giá trị này phải nằm trong một cấu hình tập trung và có thể chỉnh qua
Kconfig/control trong giới hạn an toàn.

Phải dùng monotonic time và lịch tuyệt đối:

```text
next_deadline = previous_deadline + period
```

Ưu tiên `vTaskDelayUntil()`, `esp_timer` hoặc cơ chế deadline tương đương. Không
dùng kiểu:

```text
generate -> sendto -> vTaskDelay(period)
```

vì thời gian xử lý/send sẽ cộng dồn làm cadence drift.

Khi task thức dậy muộn:

- Không tạo hàng loạt packet để “bắt kịp”.
- Tạo tối đa feature mới nhất cho thời điểm hiện tại.
- Tăng `feature_deadline_miss`.
- Advance deadline tới tick hợp lệ kế tiếp.
- Không thay timestamp để giả rằng packet được tạo đúng hạn.

Dùng thời gian nội bộ 64 bit để tính deadline/age. Chỉ cắt về `uint32_t` khi
encode trường timestamp feature theo contract cũ.

======================================================================
VI. FEATURE QUEUE — THAY THẾ YÊU CẦU CŨ
======================================================================

Yêu cầu cũ “feature queue mặc định 32” được thay thế bởi:

```text
CONFIG_WIEVAC_SIM_FEATURE_QUEUE_LEN mặc định = 1
Giới hạn cấu hình đề xuất = 1..4
```

Mặc định sử dụng `latest-wins`:

- Queue một phần tử có thể dùng `xQueueOverwrite()`.
- Nếu queue lớn hơn một, khi đầy phải bỏ packet cũ nhất trước khi nhận packet
  mới nhất.
- Mỗi lần overwrite/drop phải tăng counter.
- Fault reorder, nếu có, dùng buffer fault riêng, bounded; không tăng feature
  queue chính lên 32 chỉ để hỗ trợ reorder.

Không được gửi feature đã cũ chỉ vì nó đứng đầu queue.

TTL mặc định ban đầu:

| State | TTL mặc định |
| --- | ---: |
| WARMUP | 1500 ms |
| NORMAL | 1500 ms |
| WATCH | 350 ms |
| EMERGENCY | 180 ms |
| RECOVERY | 750 ms |

TTL là cấu hình thử nghiệm cần đo lại trên phần cứng, không phải bảo đảm vật lý.

======================================================================
VII. BỘ PHÂN XỬ UPLINK THEO DEADLINE
======================================================================

Không chỉ dùng strict-priority đơn giản. Phải có deadline check và starvation
guard.

Thứ tự logic:

```text
1. Nếu feature đang pending và đã tới hạn/quá hạn: gửi feature mới nhất trước.
2. Nếu chưa có feature tới hạn: cho phép gửi ACK/ERROR đang chờ.
3. Sau tối đa 1 gói ACK/ERROR liên tiếp: kiểm tra feature lại.
4. HELLO/HEALTH/DISCOVERY chỉ gửi khi không có feature tới hạn.
5. Sau tối đa 1 gói low-priority: kiểm tra feature lại.
```

Yêu cầu cấu hình:

```text
CONFIG_WIEVAC_SIM_MAX_P0_BURST = 1
CONFIG_WIEVAC_SIM_LOW_PRIORITY_GUARD_MS = 10
```

Trước khi gửi telemetry low-priority, nếu feature kế tiếp sẽ tới hạn trong
`LOW_PRIORITY_GUARD_MS`, hãy defer telemetry và chờ feature.

Ngoại lệ:

- Control RX vẫn phải apply `PAUSE`, `GRANT`, `SET_STATE` và lệnh an toàn ngay
  sau khi validate; đây là xử lý local, không phải chờ outbound ACK.
- ACK cho command duplicate được enqueue lại nhưng không apply side effect.
- ACK queue phải bounded và có dedupe/coalesce theo controller boot ID +
  sequence khi hợp lý.
- Không cho ACK flood làm feature starvation.

Trong discovery slot:

- Nếu discovery response xung đột với feature EMERGENCY đã tới hạn, feature
  thắng.
- Discovery response có thể thử lại epoch sau.
- Không đổi timestamp hoặc gửi lại feature cũ để thay discovery response.

======================================================================
VIII. `sendto()`, SOCKET VÀ FAILURE MODE
======================================================================

UDP không có nghĩa là `sendto()` luôn tức thời. Phải xử lý trường hợp socket
buffer đầy, Wi-Fi mất hoặc stack trả lỗi.

Yêu cầu:

- Sender dùng non-blocking hoặc send timeout hữu hạn theo API được ESP-IDF/lwIP
  hiện tại hỗ trợ.
- Thêm Kconfig:

```text
CONFIG_WIEVAC_SIM_FEATURE_SEND_TIMEOUT_MS mặc định = 10
```

- Nếu API/IDF target không hỗ trợ đúng cơ chế trên, dùng giải pháp bounded tương
  đương và ghi rõ trong README.
- Kiểm tra return value và số byte của mọi `sendto()`.
- Không retry vô hạn cùng một feature.
- Khi lỗi/EAGAIN/timeout:
  - tăng counter phù hợp;
  - bỏ feature nếu đã quá TTL;
  - ưu tiên feature mới ở tick kế tiếp.
- Không đóng/mở socket trên từng packet.
- Không gọi `esp_wifi_connect()` trong tight loop.
- Reconnect dùng exponential backoff + jitter, nhưng backoff manager không được
  block feature generator.
- Sau reconnect không replay backlog; gửi HELLO mới và feature mới nhất còn hạn.
- Không log từng feature hoặc từng lỗi lặp ở rate cao; dùng rate-limited log và
  counter.

======================================================================
IX. WI-FI LOW-LATENCY POLICY
======================================================================

Thiết lập power-save động, có Kconfig cho phép tắt/bật:

```text
WARMUP/NORMAL:    WIFI_PS_MIN_MODEM mặc định
WATCH:            WIFI_PS_NONE
EMERGENCY:        WIFI_PS_NONE
RECOVERY:         WIFI_PS_NONE trong thời gian grace, sau đó có thể MIN_MODEM
```

Yêu cầu:

- Chỉ gọi `esp_wifi_set_ps()` khi policy thực sự thay đổi.
- Không gọi API nặng trong Wi-Fi event callback.
- Nếu `esp_wifi_set_ps()` lỗi, log rate-limited và tăng counter; không reboot.
- Có tùy chọn lab `LOW_LATENCY_ALWAYS_ON` để dùng `WIFI_PS_NONE` ở mọi state khi
  đo latency.
- Ghi rõ trade-off: `WIFI_PS_NONE` giảm latency nhưng tăng tiêu thụ năng lượng.
- Không tự khẳng định DSCP/WMM được AP ưu tiên nếu chưa kiểm thử trên AP thật.

======================================================================
X. TELEMETRY KHÔNG ĐƯỢC CẢN FEATURE
======================================================================

Telemetry header hiện tại 16 byte và các port hiện tại phải được giữ ổn định
hoặc version rõ ràng:

```text
Feature uplink:   UDP 8888
Control RX:       UDP 8889
Telemetry uplink: UDP 8890
```

Quy tắc:

- HEALTH được tạo theo snapshot độc lập, mặc định 1 Hz.
- HEALTH 1 Hz là cadence mong muốn, không phải quyền chặn FEATURE.
- Nếu telemetry queue đầy, HEALTH mới thay HEALTH cũ.
- Telemetry queue mặc định 1 phần tử cho mỗi loại snapshot có thể coalesce.
- Không tích lũy nhiều HEALTH trong lúc mất mạng.
- HELLO là event-based khi có IP/reconnect, không gửi lặp nhanh.
- ERROR_STATUS/ACK có queue P0 riêng, bounded.
- Feature và telemetry dùng buffer riêng.

Để tiết kiệm airtime trước khi tích hợp Pi, triển khai hai mức health mà không
âm thầm phá wire contract cũ:

1. `HEALTH_COMPACT`
   - Message type mới `6`.
   - Không tái sử dụng một type cũ với nghĩa khác.
   - Header 16 byte hiện tại.
   - Payload đúng 64 byte.
   - Tổng UDP payload 80 byte.
   - Mặc định 1 Hz.

2. `HEALTH_EXTENDED`
   - Giữ message type `3` và payload cũ nếu code hiện tại đã có HEALTH
     144-byte.
   - Tổng UDP payload hiện tại 160 byte.
   - Mặc định 30 giây/lần, khi boot/reconnect, khi state thay đổi hoặc khi có lỗi
     quan trọng.
   - Có thể tắt periodic extended health bằng Kconfig nhưng vẫn cho phép event
     health.

Không được đổi `message_type` cũ thành payload mới mà không bump/version hoặc
định nghĩa type mới. Cập nhật enum, wire-format document và golden tests.

Mapping telemetry cần được giữ/định nghĩa:

| Message type | Tên |
| ---: | --- |
| 1 | HELLO |
| 2 | ACK |
| 3 | HEALTH_EXTENDED, tương thích HEALTH cũ |
| 4 | DISCOVERY_RESPONSE |
| 5 | ERROR_STATUS |
| 6 | HEALTH_COMPACT |

Payload `HEALTH_COMPACT` 64 byte, encode little-endian tường minh:

| Offset | Size | Field |
| ---: | ---: | --- |
| 0 | 6 | full device UID/MAC |
| 6 | 1 | node_id |
| 7 | 1 | device_type |
| 8 | 2 | zone_id |
| 10 | 1 | profile |
| 11 | 1 | operational_state |
| 12 | 1 | link_state |
| 13 | 1 | control_mode |
| 14 | 2 | flags |
| 16 | 4 | uptime_ms |
| 20 | 2 | desired_rate_x100 |
| 22 | 2 | generated_rate_x100 |
| 24 | 2 | sent_rate_x100 |
| 26 | 1 | RSSI signed int8 |
| 27 | 1 | feature_queue_depth |
| 28 | 4 | generated_count low 32 bit |
| 32 | 4 | sent_count low 32 bit |
| 36 | 4 | socket_error_count low 32 bit |
| 40 | 4 | queue_overwrite_drop_count low 32 bit |
| 44 | 4 | stale_drop_count low 32 bit |
| 48 | 4 | deadline_miss_count low 32 bit |
| 52 | 4 | latest_delta_amp float32 |
| 56 | 4 | latest_std_dev float32 |
| 60 | 4 | latest_sad_value float32 |

Định nghĩa rõ bit của `flags`, tối thiểu:

```text
bit 0: emergency_latched
bit 1: grant_active
bit 2: low_latency_wifi_active
bit 3: feature_tx_paused
bit 4: fault_injection_active
```

Các bit còn lại reserved và phải bằng 0. Không serialize raw C struct có
padding; dùng hàm encode/decode byte-wise hoặc packed contract có static asserts
và golden bytes.

Extended health giữ các counter 64 bit, heap, reconnect, lease/grant và các
thông tin chẩn đoán chi tiết không có trong compact health.

======================================================================
XI. CONTROL CONTRACT SẴN SÀNG CHO PI
======================================================================

Giữ Control V1 trên UDP 8889 với header 34 byte hiện tại:

```text
magic
version
command_type
flags
header_len
payload_len
target_kind
target_id
target_zone
controller_boot_id
sequence
lease_ms
issued_at_ms
crc32
optional HMAC-16
```

Yêu cầu:

- Encode/decode little-endian tường minh.
- Validate magic/version/header length/payload length/target/CRC/TTL trước side
  effect.
- Nếu HMAC được bật, validate HMAC trước side effect.
- Cùng `(controller_boot_id, sequence)`:
  - không apply lần hai;
  - re-ACK cùng kết quả.
- Sequence cũ bị reject và có counter.
- Command retry từ Pi sau này phải dùng cùng sequence.
- Không lưu sequence vào NVS theo từng command nếu gây wear không cần thiết;
  boot ID phân tách phiên.
- `RESET` xóa emergency latch phải là hành động explicit được xác thực; lease
  expiry hoặc Pi disconnect không được xóa latch.
- Không hard-code HMAC key production trong repository.

Tạo hai cấu hình tài liệu hóa:

```text
LAB:
  unsigned control có thể bật rõ ràng
  fault injection được phép

INTEGRATION/DEPLOYMENT:
  unsigned control mặc định tắt
  HMAC key được provision ngoài source
  legacy raw 0xFF mặc định tắt
  fault injection mặc định tắt
```

Không viết code Pi trong nhiệm vụ này.

======================================================================
XII. KCONFIG VÀ BUILD CONFIG CHUẨN
======================================================================

Mọi symbol dùng namespace:

```text
WIEVAC_SIM_
```

`main/Kconfig.projbuild` phải xuất hiện thành menu:

```text
WiEvac feature-node simulator
```

Phải kiểm tra bằng build/menuconfig thực, không chỉ xác nhận file tồn tại.

Nhóm cấu hình tối thiểu:

### Identity/network

```text
WIEVAC_SIM_WIFI_SSID
WIEVAC_SIM_WIFI_PASSWORD
WIEVAC_SIM_PI_IPV4              default "10.42.0.1"
WIEVAC_SIM_FEATURE_PORT         default 8888
WIEVAC_SIM_CONTROL_PORT         default 8889
WIEVAC_SIM_TELEMETRY_PORT       default 8890
WIEVAC_SIM_NODE_ID              range 0..254
WIEVAC_SIM_ZONE_ID
WIEVAC_SIM_DEVICE_LABEL
```

Không commit SSID/password thật. Nếu SSID/password trống, firmware phải log một
lỗi cấu hình rõ ràng và vẫn cho UART CLI hoạt động an toàn.

### Rate/deadline

```text
WIEVAC_SIM_RATE_WARMUP_HZ        default 1
WIEVAC_SIM_RATE_NORMAL_HZ        default 1
WIEVAC_SIM_RATE_WATCH_HZ         default 5
WIEVAC_SIM_RATE_EMERGENCY_HZ     default 10
WIEVAC_SIM_RATE_RECOVERY_HZ      default 2
WIEVAC_SIM_FEATURE_QUEUE_LEN     default 1, range 1..4
WIEVAC_SIM_FEATURE_TTL_NORMAL_MS default 1500
WIEVAC_SIM_FEATURE_TTL_WATCH_MS  default 350
WIEVAC_SIM_FEATURE_TTL_EMERG_MS  default 180
WIEVAC_SIM_FEATURE_TTL_RECOV_MS  default 750
WIEVAC_SIM_FEATURE_SEND_TIMEOUT_MS default 10
WIEVAC_SIM_LOW_PRIORITY_GUARD_MS default 10
WIEVAC_SIM_MAX_P0_BURST          default 1
```

Tên symbol có thể điều chỉnh để khớp convention hiện tại nhưng phải có mapping
trong README và không được trùng nghĩa.

### Telemetry

```text
WIEVAC_SIM_HEALTH_COMPACT_HZ       default 1
WIEVAC_SIM_HEALTH_EXTENDED_SEC     default 30
WIEVAC_SIM_TELEMETRY_QUEUE_LEN     default 1
```

### Wi-Fi latency/energy

```text
WIEVAC_SIM_LOW_LATENCY_ALWAYS_ON
WIEVAC_SIM_DISABLE_PS_IN_WATCH     default y
WIEVAC_SIM_DISABLE_PS_IN_EMERGENCY default y
WIEVAC_SIM_RECOVERY_PS_GRACE_MS
```

### Control/security

```text
WIEVAC_SIM_CONTROL_MODE
WIEVAC_SIM_EMERGENCY_REQUIRES_GRANT
WIEVAC_SIM_CONTROLLER_LEASE_MS
WIEVAC_SIM_ALLOW_UNSIGNED_LAB_CONTROL
WIEVAC_SIM_ALLOW_LEGACY_0XFF       default n
WIEVAC_SIM_CONTROL_HMAC_KEY
```

HMAC key không được có giá trị bí mật mặc định.

Build ESP32 Classic và ESP32-S3 dùng build directory và sdkconfig riêng. README
phải đưa lệnh chính xác cho phiên bản ESP-IDF hiện tại, tránh một board ghi đè
sdkconfig của board khác. Mỗi node ID khác nhau phải có config riêng.

======================================================================
XIII. COUNTER VÀ ĐO THỜI GIAN
======================================================================

Thêm/kiểm tra tối thiểu các counter:

```text
feature_scheduled_ticks
feature_generated
feature_sent
feature_send_errors
feature_queue_overwrites
feature_stale_drops
feature_deadline_misses
feature_suppressed_no_grant
feature_suppressed_paused
ack_enqueued
ack_dropped_or_coalesced
health_compact_sent
health_extended_sent
telemetry_deferred_for_feature
wifi_reconnect_count
```

Đo:

```text
generation_lateness_us = generated_at - scheduled_deadline
queue_age_us           = send_start - generated_at
send_call_duration_us  = send_return - send_start
```

Giữ current/max và cửa sổ thống kê bounded. Không lưu lịch sử vô hạn trong RAM.
Không thay đổi feature packet 17 byte để nhét các metric này; gửi qua health.

Timestamp 17 byte giúp Pi sau này đánh giá tuổi dữ liệu, nhưng vì clock Pi và
ESP khác nhau, tài liệu phải lưu ý cần boot/clock mapping hoặc dùng packet gap
khi chưa đồng bộ clock.

======================================================================
XIV. FAULT INJECTION KHÔNG ĐƯỢC PHÁ SCHEDULER
======================================================================

- Fault jitter không được thực hiện bằng `vTaskDelay()` trong feature generator
  hoặc sender.
- Dùng delayed-deadline buffer riêng, bounded.
- Fault pause không được block control RX, HEALTH snapshot hoặc Wi-Fi manager.
- Fault loss chỉ drop ở tầng ứng dụng và tăng `injected_drop`.
- `generated` vẫn phản ánh cadence generator; `sent` phản ánh uplink.
- Reorder/duplicate dùng buffer riêng và không biến feature queue chính thành
  backlog.
- Fault mặc định tắt sau boot.
- Khi test latency thật, phải có cách xác nhận mọi fault đều tắt.

======================================================================
XV. TEST BẮT BUỘC
======================================================================

### Compile/wire tests

- `sizeof(csi_feature_packet_t) == 17`.
- Golden feature bytes tương thích Python `<BfffI>`.
- HEALTH_COMPACT header + payload đúng 80 byte.
- Golden byte offsets của HEALTH_COMPACT.
- CRC telemetry/control đúng.
- Không serialize padding.

### Scheduler tests với fake clock nếu có thể

- Tick theo absolute deadline, không drift theo thời gian xử lý.
- Wake-up muộn không tạo burst catch-up.
- NORMAL/WATCH/EMERGENCY/RECOVERY tạo đúng cadence.
- Chuyển rate không tạo double-send hoặc khoảng nghỉ không cần thiết.
- Timestamp là generation time.

### Arbitration tests

1. FEATURE và HEALTH cùng deadline: FEATURE được chọn trước.
2. FEATURE pending và ACK queue có nhiều phần tử: không quá
   `MAX_P0_BURST`, FEATURE không starvation.
3. HEALTH queue đầy: HEALTH mới thay HEALTH cũ.
4. FEATURE queue đầy: feature mới nhất thắng.
5. Discovery slot trùng FEATURE EMERGENCY: FEATURE thắng.
6. Socket send chậm/lỗi: generator cadence vẫn tiếp tục.
7. Reconnect: không replay backlog.
8. Feature quá TTL: drop, không gửi.
9. Không grant: feature uplink dừng nhưng generator/health/control vẫn sống.
10. Lease expiry trong emergency: emergency latch vẫn giữ.

### Hardware tests

Build và flash ít nhất:

- một ESP32 Classic;
- một ESP32-S3.

Dùng Wireshark/tcpdump trên Pi hoặc máy nhận lab, chưa cần viết controller Pi.

Mỗi state chạy ổn định ít nhất 60 giây sau thời gian chuyển trạng thái:

| State | Số FEATURE kỳ vọng trong 60 s |
| --- | ---: |
| NORMAL | khoảng 60 |
| WATCH | khoảng 300 |
| EMERGENCY | khoảng 600 |
| RECOVERY | khoảng 120 |

Đây là số kỳ vọng khi mạng tốt, fault tắt và grant hợp lệ; phải báo actual
generated, sent và received riêng, không che giấu mất gói.

Test thêm:

- HEALTH trùng thời điểm với FEATURE.
- Gửi burst command duplicate để tạo ACK.
- Tắt/restart AP.
- Tắt/restart máy nhận.
- RSSI tốt và RSSI yếu.
- `LOW_LATENCY_ALWAYS_ON` bật/tắt.
- Soak ít nhất một giờ.

Phân tích:

- cadence generation;
- inter-arrival FEATURE tại máy nhận;
- p50/p95/p99 packet gap;
- deadline miss;
- stale drop;
- queue overwrite;
- send error;
- telemetry deferred count.

Không đưa ra ngưỡng đạt tuyệt đối giả tạo trước khi đo. Tuy nhiên phải chứng minh:

- telemetry không tạo backlog;
- ACK burst không làm feature starvation;
- không gửi feature quá TTL;
- queue luôn bounded;
- sender failure không làm generator drift;
- EMERGENCY đạt gần 10 Hz trong điều kiện lab tốt và ghi rõ sai số đo được.

======================================================================
XVI. TÀI LIỆU VÀ BÀN GIAO
======================================================================

Cập nhật:

```text
simulator/esp32_feature_node/README.md
HUONG_DAN_VAN_HANH_DAY_DU.md nếu file này thuộc simulator hiện tại
```

Tài liệu phải có:

- Sơ đồ task/queue/socket ownership.
- Thứ tự priority và starvation guard.
- Feature rate, period và TTL.
- Giải thích feature generation độc lập nhưng một radio phát tuần tự.
- Kconfig đầy đủ.
- Cách cấu hình riêng ESP32 Classic/ESP32-S3 và từng node ID.
- Wire format FEATURE, HEALTH_COMPACT, HEALTH_EXTENDED, control.
- Cách kiểm tra menuconfig có menu WiEvac.
- Cách bắt gói Wireshark/tcpdump.
- Cách đo cadence, packet gap và stale packet.
- Trade-off power-save/latency.
- Phân biệt application fault với RF collision.
- Các contract controller Pi phải tuân thủ sau này, nhưng không viết code Pi.

Kết quả cuối của agent phải báo:

1. Audit kiến trúc cũ và nguyên nhân gây nguy cơ delay.
2. Danh sách file đã sửa.
3. Kiến trúc sau sửa.
4. Mọi Kconfig thêm/đổi.
5. Wire contract mới/chỉ được bổ sung, đặc biệt HEALTH_COMPACT.
6. Build result cho `esp32` và `esp32s3`.
7. Test đã chạy và kết quả.
8. Test phần cứng chưa chạy nếu môi trường không có board.
9. Giới hạn còn lại do Wi-Fi/UDP không phải hard real-time.

Không commit hoặc push nếu người dùng chưa yêu cầu.

======================================================================
XVII. TIÊU CHÍ HOÀN THÀNH
======================================================================

Chỉ coi nhiệm vụ hoàn thành khi:

- Feature UDP 8888 vẫn đúng 17 byte.
- Scheduler dùng deadline tuyệt đối và không drift do `sendto()`.
- Feature generator không phụ thuộc telemetry/control sender.
- Feature queue mặc định 1 và latest-wins.
- Không backlog/replay feature cũ.
- TTL và stale-drop hoạt động theo state.
- ACK/ERROR có burst cap và không làm feature starvation.
- HEALTH/DISCOVERY nhường feature đã tới hạn.
- HEALTH_COMPACT đúng 80 byte và có golden test.
- Power-save chuyển sang low-latency trong WATCH/EMERGENCY.
- Socket/reconnect/fault đều bounded và không block generator.
- Menu Kconfig WiEvac thực sự xuất hiện.
- Build được cả `esp32` và `esp32s3`, hoặc báo blocker môi trường chính xác.
- Không có thay đổi code Pi hoặc DSP thật.
- Tài liệu đủ rõ để controller Pi sau này triển khai đúng contract.

## KẾT THÚC PROMPT
