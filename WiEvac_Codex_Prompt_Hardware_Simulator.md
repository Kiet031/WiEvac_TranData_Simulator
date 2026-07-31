# PROMPT CHO CODEX — FIRMWARE NODE MÔ PHỎNG ESP32 CLASSIC VÀ ESP32-S3

Đặt file này tại thư mục gốc repository WiEvac và yêu cầu Codex đọc cùng `AGENTS.md`.

---

## BẮT ĐẦU PROMPT

Bạn là kỹ sư firmware ESP-IDF. Hãy triển khai một **project firmware mô phỏng độc lập** trong repository WiEvac để chạy trên cả ESP32 Classic và ESP32-S3.

Firmware không thu CSI thật. Mỗi board tự sinh các feature CSI giả có đúng cấu trúc gói đầu ra của firmware thật, gửi về Raspberry Pi 5 và phản hồi lệnh điều phối. Mục tiêu là dùng các board thật làm traffic/scenario generators để kiểm tra hệ điều phối động và dashboard Pi ở giai đoạn sau.

Repository:

`https://github.com/phamtridung10112005-stack/Wifi`

======================================================================
I. PHẠM VI
======================================================================

Phải thực hiện:

- Firmware ESP-IDF dùng chung cho target `esp32` và `esp32s3`.
- Generator tạo feature giả.
- State machine và scenario engine.
- UDP feature uplink, control receiver và telemetry.
- UART command interface để test khi chưa có chương trình Pi mới.
- Kconfig/NVS.
- Unit/component tests có thể chạy.
- Tài liệu build, flash, cấu hình và wire format.

Không thực hiện:

- Không viết hoặc sửa chương trình chạy trên Raspberry Pi.
- Không tạo Web UI.
- Không sửa `pi_v5_ai_core.py`.
- Không sửa pipeline CSI/DSP thật trong `main/app_main.c`.
- Không dùng ESP-NOW/CSI để giả lập khi chỉ cần sinh feature cuối.
- Không thay đổi dữ liệu huấn luyện, AI hoặc D* Lite.

======================================================================
II. ĐỌC REPOSITORY VÀ BẢO VỆ WORKTREE
======================================================================

Trước khi sửa:

1. Đọc `AGENTS.md`.
2. Đọc:
   - `README.md`
   - `main/app_main.c`
   - `pi_v5_ai_core.py`
   - `csi-algorithm-review.md`
   - CMake, manifest và `sdkconfig.defaults`
3. Bỏ qua `.agent/`, `.agents/`, `.claude/`, `.gitnexus/`, `CLAUDE.md` và `AGENT.md`.
4. Chạy `git status`; không ghi đè thay đổi của người dùng.
5. Báo cáo ngắn gọn packet contract và các file dự kiến tạo.
6. Tạo nhánh `feature/esp32-hardware-simulator` nếu working tree cho phép.
7. Không commit và không push nếu người dùng chưa yêu cầu.

Tất cả code mới phải nằm dưới:

```text
simulator/esp32_feature_node/
```

Không sửa firmware thật chỉ để tái sử dụng code. Nếu cần dùng chung định nghĩa, sao chép tối thiểu packet contract vào simulator và ghi rõ nguồn tham chiếu.

======================================================================
III. PACKET CONTRACT BẮT BUỘC
======================================================================

Feature uplink phải giống hệt repo:

```c
typedef struct __attribute__((packed)) {
    uint8_t  node_id;
    float    delta_amp;
    float    std_dev;
    float    sad_value;
    uint32_t timestamp;
} csi_feature_packet_t;
```

Yêu cầu:

- `static_assert(sizeof(csi_feature_packet_t) == 17)`.
- UDP destination mặc định: `10.42.0.1:8888`.
- Payload luôn đúng 17 byte.
- Tương thích bit-level với:

```python
struct.unpack("<BfffI", data)
```

- Không thêm header, sequence, zone hoặc CRC vào datagram feature 17 byte.
- `timestamp` dùng `(uint32_t)(esp_timer_get_time() / 1000)`.
- Kiểm tra float bằng `isfinite()` trước khi enqueue.
- Node ID phải cấu hình `0..254`; không dùng duy nhất byte cuối MAC.
- Toàn bộ MAC được dùng làm device UID trong telemetry.

Pi hiện tại chỉ nhận `len(data) == 17`; do đó feature plane không được thay đổi.

======================================================================
IV. CẤU TRÚC PROJECT
======================================================================

Tạo project ESP-IDF độc lập, ưu tiên:

```text
simulator/esp32_feature_node/
  CMakeLists.txt
  sdkconfig.defaults
  README.md
  main/
    CMakeLists.txt
    Kconfig.projbuild
    app_main.c
    sim_packet.h
    sim_config.c
    sim_config.h
    sim_generator.c
    sim_generator.h
    sim_scenario.c
    sim_scenario.h
    sim_transport.c
    sim_transport.h
    sim_control.c
    sim_control.h
    sim_health.c
    sim_health.h
```

Có thể điều chỉnh tên file nhưng phải tách rõ:

- Packet compatibility.
- Synthetic generator.
- Scenario/state.
- Wi-Fi/UDP transport.
- Control parser.
- Health/metrics.
- Configuration.

Không cấp phát heap theo từng packet sau khởi tạo. Mọi queue và buffer phải bounded.

======================================================================
V. HỖ TRỢ ESP32 CLASSIC VÀ ESP32-S3
======================================================================

- Dùng ESP-IDF, không dùng Arduino.
- Cùng một codebase build cho `esp32` và `esp32s3`.
- Dùng `CONFIG_IDF_TARGET_ESP32` và `CONFIG_IDF_TARGET_ESP32S3` chỉ khi thật sự cần khác biệt.
- Không phụ thuộc API chỉ có trên S3.
- Gửi device type trong telemetry:
  - `ESP32_CLASSIC = 1`
  - `ESP32_S3 = 2`
- Không yêu cầu GPIO đặc thù để chạy chức năng chính.
- UART console phải hoạt động trên cả hai target.

Build riêng:

```bash
idf.py -C simulator/esp32_feature_node -B build_esp32 set-target esp32
idf.py -C simulator/esp32_feature_node -B build_esp32 build

idf.py -C simulator/esp32_feature_node -B build_esp32s3 set-target esp32s3
idf.py -C simulator/esp32_feature_node -B build_esp32s3 build
```

Nếu cú pháp ESP-IDF đang dùng khác, chọn lệnh tương đương và ghi lại chính xác.

======================================================================
VI. MÔ HÌNH MỖI BOARD
======================================================================

Mặc định:

- Một board vật lý = một node.
- Một socket feature.
- Một node ID.
- Một zone ID.

Không bật nhiều node ảo mặc định. Nếu triển khai optional virtual-node mode:

- Phải ghi rõ chỉ dùng cho parser/load test.
- Không được dùng kết quả đó để đánh giá collision/airtime thực.

======================================================================
VII. GENERATOR FEATURE GIẢ
======================================================================

Generator sinh trực tiếp:

- `delta_amp`
- `std_dev`
- `sad_value`

Không giả raw CSI và không chạy lại DSP.

Nguyên tắc:

- Dùng PRNG xác định được bằng seed.
- Dùng baseline + multiplier + bounded noise.
- Có ramp thay vì nhảy giá trị trừ khi scenario yêu cầu shock.
- Không sinh NaN/Inf.
- Clamp theo giới hạn cấu hình.
- Không tuyên bố giá trị giả phản ánh chính xác số người thực.
- Các giá trị mặc định chỉ để kích hoạt và quan sát luồng phần mềm; tất cả phải chỉnh được bằng Kconfig/control.

API generator cần hỗ trợ:

```text
init(seed, profile)
set_profile(profile)
set_manual_targets(delta, std, sad)
set_noise(amplitude)
set_ramp(duration)
generate(now_ms) -> csi_feature_packet_t fields
reset()
```

======================================================================
VIII. SCENARIO PROFILES
======================================================================

Triển khai:

1. `QUIET_BASELINE`
   - Giá trị ổn định quanh baseline.

2. `LOCAL_WATCH`
   - Ramp lên mức hoạt động cao hơn để một node trở thành điểm nóng.

3. `EMERGENCY_HOTSPOT`
   - Xáo trộn cao/burst, rate cap cao và hỗ trợ grant.

4. `ZONE_SPREAD`
   - Yên tĩnh trong thời gian cấu hình rồi ramp lên.
   - Dùng để kiểm tra discovery của Pi.

5. `STATIC_OBSTRUCTION`
   - Delta cao tương đối, SAD thấp tương đối.
   - Chỉ là stimulus kiểm thử phần mềm.

6. `BASELINE_DRIFT`
   - Bounded random walk chậm.

7. `NOISY_SENSOR`
   - Noise và burst tăng.

8. `RECOVERY_RAMP`
   - Giảm dần về baseline.

9. `MANUAL`
   - Target và noise do người dùng/Pi điều khiển.

Mỗi profile phải có config:

- Baseline delta/std/SAD.
- Multiplier/target.
- Noise amplitude.
- Warm-up.
- Start delay.
- Ramp up.
- Hold.
- Ramp down.
- Duration.
- Seed.

======================================================================
IX. STATE MACHINE
======================================================================

Operational state:

```text
BOOT -> WARMUP -> NORMAL -> WATCH -> EMERGENCY -> RECOVERY -> NORMAL
```

Link state:

```text
CONNECTING
HEALTHY
DEGRADED
DISCONNECTED
```

Control mode:

```text
AUTONOMOUS
PI_CONTROLLED
HYBRID
```

Hành vi:

- `AUTONOMOUS`: timeline scenario tự đổi state và profile.
- `PI_CONTROLLED`: Pi đổi state/rate/scenario; emergency feature phải tuân thủ grant nếu cấu hình bật.
- `HYBRID`: profile tự diễn biến, Pi điều khiển quyền và cadence gửi.
- Emergency latch không tự hạ về NORMAL khi controller lease hết.
- Recovery phải qua command hoặc timeline hợp lệ.
- Node vẫn gửi HEALTH khi bị khóa feature.

======================================================================
X. RATE SCHEDULER
======================================================================

Mặc định Kconfig:

```text
WARMUP:    1 Hz
NORMAL:    1 Hz
WATCH:     5 Hz
EMERGENCY: 10 Hz
RECOVERY:  2 Hz
HEALTH:    1 Hz
```

Yêu cầu:

- Các số trên là mặc định thử nghiệm, không hard-code rải rác.
- Dùng monotonic clock và token bucket/deadline scheduler.
- Không dùng delay dài khóa toàn task.
- Không resend cùng packet/timestamp để giả tốc độ.
- Mỗi tick hợp lệ tạo một feature mới.
- Đo actual generated rate và sent rate.
- Trong emergency grant-mode:
  - P0/HEALTH vẫn hoạt động.
  - Chỉ gửi feature khi có grant còn hạn.
  - Grant chứa `grant_id`, `max_packets`, `deadline`.
  - Hết grant dừng feature.

======================================================================
XI. WI-FI VÀ FEATURE TRANSPORT
======================================================================

Wi-Fi STA:

- SSID/password/Pi IP từ Kconfig/NVS.
- Event handler ngắn.
- Reconnect exponential backoff + jitter.
- Không tight-loop `esp_wifi_connect()`.
- Không tạo packet/socket trong event callback.

Feature queue:

- Bounded, mặc định 32.
- Producer generator enqueue non-blocking.
- Nếu đầy, latest feature wins hoặc drop cũ; tăng counter.
- Sender kiểm tra `sendto()` và byte count.
- Socket failure không crash/reboot loop.
- Packet stale bị drop.

Không log từng feature ở chế độ bình thường.

======================================================================
XII. CONTROL V1
======================================================================

Node listen UDP `8889`.

Định nghĩa envelope nhị phân bounded với:

```text
magic
version
message_type
flags
header_len
payload_len
target_kind
target_id
target_zone
controller_boot_id
command_sequence
ttl_or_lease_ms
crc32
```

Không truyền raw C struct có padding; encode/decode tường minh và định nghĩa endian.

Command:

```text
SET_MODE
SET_STATE
SET_SCENARIO
SET_RATE
SET_PROFILE_PARAMS
START
PAUSE
RESET
GRANT
DISCOVERY_WINDOW
SET_FAULTS
PING
```

Yêu cầu:

- Validate magic/version/length/target/CRC/TTL trước side effect.
- Command sequence chống replay đơn giản.
- Duplicate command không reapply nhưng phải re-ACK.
- Command không hợp lệ tăng counter và bị bỏ.
- Raw `0xFF` chỉ hỗ trợ nếu `CONFIG_WIEVAC_SIM_ALLOW_LEGACY_0XFF` bật; mặc định tắt.
- Thiết kế để có thể thêm HMAC sau, nhưng không tự tạo key production giả.

======================================================================
XIII. DISCOVERY WINDOW
======================================================================

Node nhận:

- Discovery epoch.
- Zone target.
- Slot count.
- Slot duration.
- Guard.

Chọn slot:

```text
slot = hash(device_uid || boot_id || epoch) % slot_count
```

Thêm jitter nhỏ nằm trong slot.

Không dùng `node_id * 2 ms`.

Nếu không có xác nhận, thử lại epoch sau. Không tuyên bố collision-free.

Trong slot, node gửi một `HEALTH/DISCOVERY_RESPONSE` hoặc latest feature theo flags của command.

======================================================================
XIV. TELEMETRY
======================================================================

Node gửi telemetry về UDP `8890`.

Message types:

```text
HELLO
ACK
HEALTH
DISCOVERY_RESPONSE
ERROR_STATUS
```

HEALTH tối thiểu:

- Device UID.
- Node ID, zone, device type.
- Firmware/build version.
- Scenario/state/link/control mode.
- Uptime.
- Desired/generated/sent rate.
- Generated/sent/send-error counters.
- Queue drop và stale drop.
- Injected drop/duplicate/reorder.
- Queue depth/high-water mark.
- Last command sequence.
- Lease remaining/age.
- RSSI.
- Free heap/minimum free heap.
- Wi-Fi reconnect count.
- Current delta/std/SAD.

Yêu cầu:

- Datagram bounded.
- Có magic/version/type/length/sequence/CRC.
- Không dùng JSON dài trên đường telemetry định kỳ.
- Không gửi telemetry vào port `8888`.
- Viết tài liệu byte offset và endian.

======================================================================
XV. FAULT INJECTION
======================================================================

Triển khai cấu hình độc lập:

- Random drop percentage.
- Burst loss length.
- Jitter min/max.
- Duplicate percentage.
- Reorder percentage với buffer bounded.
- Pause TX duration.
- Forced link state/lease expiry.

Yêu cầu:

- Dùng PRNG seed để tái lập.
- Không block sender bằng delay dài; dùng deadline queue.
- Counter `injected_*` tách khỏi `socket_error`.
- Fault injection mặc định tắt.
- Ghi rõ đây là lỗi tầng ứng dụng, không phải RF collision thật.

======================================================================
XVI. UART COMMAND INTERFACE
======================================================================

Vì chương trình Pi mới chưa được viết, cung cấp UART CLI tối thiểu:

```text
status
start
pause
reset
mode <autonomous|controlled|hybrid>
state <normal|watch|emergency|recovery>
scenario <name>
rate <hz>
manual <delta> <std> <sad>
noise <value>
fault loss <percent>
fault jitter <min_ms> <max_ms>
fault clear
help
```

Parser phải bounded, kiểm tra input và không dùng hàm dễ tràn buffer.

======================================================================
XVII. CẤU HÌNH
======================================================================

Tạo Kconfig cho:

- Wi-Fi SSID/password.
- Pi IP.
- Feature/control/telemetry port.
- Node ID `0..254`.
- Zone ID.
- Device label.
- Control mode.
- Default scenario/seed.
- Baseline/target/noise/ramp.
- State rates.
- Queue sizes.
- Controller lease.
- Grant mode.
- Fault injection defaults.
- Legacy `0xFF`.

Thông tin thay đổi lúc chạy có thể lưu NVS bằng command explicit. Không ghi NVS theo từng packet.

======================================================================
XVIII. QUY TẮC COMMENT CODE
======================================================================

Các phần quan trọng bắt buộc có comment tiếng Việt rõ ràng:

1. Mỗi module có comment đầu file:
   - Mục đích.
   - Trách nhiệm.
   - Điều không được làm trong module.

2. Mỗi public struct/enum/function có Doxygen comment:
   - Ý nghĩa.
   - Input/output.
   - Thread/task ownership.
   - Có block hay không.

3. Wire format:
   - Comment byte offset, size và endian của từng trường.
   - Giải thích vì sao feature phải đúng 17 byte.

4. State machine:
   - Comment điều kiện chuyển trạng thái.
   - Invariant của emergency latch, grant và lease.

5. Queue/concurrency:
   - Comment task nào là producer/consumer.
   - Drop policy và lý do.

6. Fault injection:
   - Comment phân biệt lỗi mô phỏng và lỗi Wi-Fi thật.

7. Error handling:
   - Comment lý do retry/backoff khi không hiển nhiên.

Không comment từng phép gán hoặc lặp lại nguyên văn code. Comment phải giải thích “vì sao”, invariant hoặc failure mode, không chỉ mô tả “đang làm gì”.

======================================================================
XIX. KIỂM THỬ
======================================================================

Packet:

- `sizeof == 17`.
- Golden bytes tương thích `<BfffI>`.
- Timestamp/node ID đúng.
- NaN/Inf bị reject.

Generator:

- Cùng seed cho cùng chuỗi.
- Ramp đúng hướng.
- Clamp đúng.
- Không NaN/Inf trong soak generation.

State/control:

- Mọi transition hợp lệ.
- Transition sai bị reject.
- Duplicate command re-ACK, không reapply.
- Lease expiry trong emergency giữ latch.
- Grant hết hạn dừng feature.

Transport:

- Queue bounded.
- Latest-wins khi đầy.
- `sendto` error được đếm.
- Reconnect không tight-loop.

Fault:

- Drop/jitter/duplicate/reorder đúng seed.
- Counter lỗi mô phỏng tách socket error.

Build:

- Build `esp32`.
- Build `esp32s3`.
- Chạy `git diff --check`.

Hardware test plan:

- Flash ít nhất một ESP32 Classic và một ESP32-S3.
- Gán node ID khác nhau.
- Dùng Wireshark/tcpdump xác nhận payload feature 17 byte.
- Chạy NORMAL/WATCH/EMERGENCY/RECOVERY.
- Tắt/restart Pi.
- Tắt/restart AP.
- Soak ít nhất một giờ.

======================================================================
XX. TIÊU CHÍ HOÀN THÀNH
======================================================================

Chỉ hoàn thành khi:

- Code chỉ nằm trong simulator project và tài liệu trực tiếp liên quan.
- Không có thay đổi DSP/Pi runtime.
- Hai target build thành công hoặc ghi rõ blocker môi trường.
- Feature 17 byte tương thích Pi hiện tại.
- UART CLI dùng được khi chưa có Pi controller mới.
- UDP control/telemetry đã định nghĩa rõ cho giai đoạn Pi sau.
- Queue/buffer/memory bounded.
- Scenario/fault tái lập bằng seed.
- Các phần code quan trọng được comment đúng quy tắc.
- README có build/flash/config/test/wire format.
- Báo cáo tất cả file sửa/tạo, test đã chạy và giới hạn chưa kiểm chứng.

======================================================================
XXI. CÁCH LÀM VÀ BÀN GIAO
======================================================================

1. Trước tiên báo cáo packet contract và kế hoạch module.
2. Sau đó triển khai toàn bộ, không chỉ viết skeleton.
3. Build cả hai target.
4. Chạy test có thể chạy.
5. Xem toàn bộ diff và xác nhận không sửa firmware thật/Pi.

Kết quả cuối:

- Danh sách file.
- Kiến trúc module/task.
- Wire format feature/control/telemetry.
- Bảng Kconfig.
- Hướng dẫn build/flash.
- UART commands.
- Kết quả build/test.
- Giới hạn của mô phỏng.
- Danh sách contract Pi cần triển khai ở giai đoạn sau.

Không che giấu test chưa chạy. Không tuyên bố dữ liệu giả tương đương dữ liệu CSI thật hoặc hệ thống không thể mất gói/collision.

## KẾT THÚC PROMPT

