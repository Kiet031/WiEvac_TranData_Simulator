# KẾ HOẠCH TRIỂN KHAI NODE MÔ PHỎNG WIEVAC

## 1. Mục tiêu

Tạo một firmware mô phỏng dùng chung cho:

- ESP32 Classic.
- ESP32-S3.

Mỗi board tự tạo các feature CSI giả có cấu trúc giống hệt gói thật trong repository, gửi về Raspberry Pi 5 và phản hồi các lệnh điều phối. Firmware phục vụ:

- Kiểm tra chương trình nhận dữ liệu trên Pi.
- Đo lưu lượng, độ trễ, mất gói và khả năng chịu tải.
- Quan sát chuyển đổi `NORMAL`, `WATCH`, `EMERGENCY`, `RECOVERY`.
- Thử grant, discovery window, lease, rate limit và fault injection.
- Cung cấp telemetry để giao diện Web trên Pi được xây dựng ở giai đoạn sau.

Giai đoạn này chỉ triển khai firmware phần cứng. Không viết Web UI, controller hoặc dịch vụ chạy trên Pi.

## 2. Kết quả tham chiếu từ repository

Firmware thật trong `main/app_main.c` tạo gói:

```c
typedef struct __attribute__((packed)) {
    uint8_t  node_id;
    float    delta_amp;
    float    std_dev;
    float    sad_value;
    uint32_t timestamp;
} csi_feature_packet_t;
```

Đặc điểm tương thích:

| Thuộc tính | Giá trị |
| --- | --- |
| Kích thước | 17 byte |
| Endian | Little-endian trên ESP32 |
| Python format | `<BfffI` |
| Uplink Pi | UDP port `8888` |
| Node nhận control | UDP port `8889` |
| Pi mặc định | `10.42.0.1` |
| Timestamp | Millisecond monotonic, cắt còn `uint32_t` |
| Pi hiện tại | Chỉ xử lý datagram có `len(data) == 17` |

Ba float là đầu ra sau Median → Dual EMA → Welford → SAD. Firmware mô phỏng không chạy lại DSP và không giả CSI thô; nó sinh trực tiếp ba feature cuối.

## 3. Nguyên tắc kiến trúc

### 3.1. Không chạm firmware CSI thật

Tạo một ESP-IDF project độc lập:

```text
simulator/
  esp32_feature_node/
    CMakeLists.txt
    sdkconfig.defaults
    main/
      CMakeLists.txt
      Kconfig.projbuild
      app_main.c
      sim_packet.h
      sim_config.c/.h
      sim_generator.c/.h
      sim_scenario.c/.h
      sim_transport.c/.h
      sim_control.c/.h
      sim_health.c/.h
```

Không sửa thuật toán trong `main/app_main.c` của firmware thật.

### 3.2. Một board là một node

Mỗi ESP32 Classic hoặc ESP32-S3 đại diện cho một node vật lý.

Không dùng một board giả nhiều node khi đánh giá collision, airtime hoặc tranh chấp Wi-Fi, vì nhiều ID trên cùng một radio không mô phỏng đúng nhiều thiết bị. Chế độ nhiều node ảo, nếu có, chỉ dùng để thử parser/tải Pi và phải tắt mặc định.

### 3.3. Hai mặt phẳng dữ liệu

1. Feature plane:

- UDP `8888`.
- Datagram đúng 17 byte.
- Tương thích ngay với `pi_v5_ai_core.py`.

2. Simulator telemetry/control plane:

- Node nhận control tại UDP `8889`.
- Node gửi `HELLO`, `ACK`, `HEALTH` về UDP `8890`.
- Gói telemetry có magic/version/type/length/sequence/CRC và được tài liệu hóa riêng.
- Pi hiện tại có thể bỏ qua mặt phẳng này; dashboard Pi sau này sẽ sử dụng.

## 4. State machine của node mô phỏng

Trạng thái hoạt động:

```text
BOOT
  -> WARMUP
  -> NORMAL
  -> WATCH
  -> EMERGENCY
  -> RECOVERY
  -> NORMAL
```

Trạng thái kết nối:

```text
CONNECTING
HEALTHY
DEGRADED
DISCONNECTED
```

Chế độ điều khiển:

- `AUTONOMOUS`: node tự chạy timeline scenario.
- `PI_CONTROLLED`: Pi quyết định state, rate, grant và discovery.
- `HYBRID`: node tự sinh diễn biến feature, Pi điều khiển quyền/tốc độ gửi.

## 5. Hồ sơ dữ liệu giả

Không coi các giá trị giả là dữ liệu CSI vật lý. Mọi profile dùng baseline và hệ số tương đối có thể cấu hình.

Các profile:

1. `QUIET_BASELINE`
   - Feature ổn định quanh baseline.
   - Nhiễu nhỏ, có seed để tái lập.

2. `LOCAL_WATCH`
   - Ramp từ baseline sang mức xáo trộn cao hơn.
   - Dùng để kiểm tra một node trở thành điểm nóng.

3. `EMERGENCY_HOTSPOT`
   - Xáo trộn cao, burst có kiểm soát.
   - Gửi theo grant khi ở `PI_CONTROLLED`.

4. `ZONE_SPREAD`
   - Node bắt đầu yên tĩnh rồi ramp sau một thời điểm cấu hình.
   - Dùng để kiểm tra discovery phát hiện điểm nóng mới.

5. `STATIC_OBSTRUCTION`
   - Delta tăng nhưng SAD giữ tương đối thấp.
   - Dùng để kiểm tra luồng yêu cầu calibrate; không khẳng định mô phỏng đúng vật cản thật.

6. `BASELINE_DRIFT`
   - Baseline dịch chuyển chậm bằng bounded random walk.

7. `NOISY_SENSOR`
   - Noise/burst tăng nhưng giá trị luôn hữu hạn và được giới hạn.

8. `RECOVERY_RAMP`
   - Feature giảm dần về baseline trước khi về `NORMAL`.

9. `MANUAL`
   - Nhận trực tiếp target delta/std/SAD và noise amplitude từ control.

Mỗi profile phải có:

- Seed PRNG.
- Warm-up duration.
- Ramp-up/ramp-down duration.
- Baseline và multiplier.
- Giới hạn min/max.
- Không sinh NaN hoặc infinity.

## 6. Điều phối tốc độ

Giá trị mặc định ban đầu:

| State | Rate cap |
| --- | ---: |
| WARMUP | 1 Hz |
| NORMAL | 1 Hz |
| WATCH | 5 Hz |
| EMERGENCY | 10 Hz |
| RECOVERY | 2 Hz |
| HEALTH | 1 Hz |

Các rate là cấu hình thử nghiệm, không phải thông số tối ưu đã được chứng minh.

Scheduler dùng monotonic time/token bucket:

- Không dùng delay dài khóa task.
- Feature mới được tạo theo đúng rate.
- Không resend cùng timestamp để giả tăng rate.
- Trong EMERGENCY có thể yêu cầu grant.
- Node không có grant vẫn gửi health và tham gia discovery.

## 7. Control protocol dành cho Pi giai đoạn sau

Control envelope V1 cần có:

- Magic.
- Version.
- Message type.
- Header/payload length.
- Target kind: node, zone hoặc all-lab.
- Target ID/zone.
- Controller boot ID.
- Command sequence.
- TTL/lease.
- CRC32.

Command tối thiểu:

- `SET_MODE`
- `SET_STATE`
- `SET_SCENARIO`
- `SET_RATE`
- `SET_PROFILE_PARAMS`
- `START`
- `PAUSE`
- `RESET`
- `GRANT`
- `DISCOVERY_WINDOW`
- `SET_FAULTS`
- `PING`

Node phải:

- Validate length/version/CRC.
- Dedupe command sequence.
- Không áp dụng side effect hai lần.
- Re-ACK command duplicate hợp lệ.
- Hết lease trong EMERGENCY thì giữ emergency latch.

Raw `0xFF` có thể hỗ trợ dưới cờ legacy chỉ để tương thích lệnh calibrate cũ.

## 8. Fault injection

Fault injection ở tầng ứng dụng:

- Drop xác suất.
- Burst loss.
- Jitter.
- Duplicate.
- Reorder có bounded buffer.
- Artificial send pause.
- Controller lease timeout.
- Wi-Fi disconnect/reconnect theo lệnh cục bộ nếu an toàn.

Phải tách counter:

- Packet thật sự lỗi do socket/Wi-Fi.
- Packet cố ý drop bởi simulator.

Không mô tả application drop là collision RF thật.

## 9. Telemetry cho Web UI Pi sau này

HEALTH cần cung cấp:

- Node ID, zone, device type.
- Firmware/build version.
- Scenario, operational state, link state.
- Uptime.
- Desired rate và measured rate.
- Generated/sent/error counters.
- Injected drop/duplicate/reorder counters.
- Queue depth/high-water mark.
- Last command sequence và lease age.
- RSSI.
- Free heap/minimum free heap.
- Reconnect count.
- Current delta/std/SAD.

Telemetry dùng datagram bounded, không JSON dài và không gửi vào port feature `8888`.

## 10. Cấu hình phần cứng

Kconfig/NVS:

- SSID/password.
- Pi IP.
- Node ID `0..254`.
- Zone ID.
- Device label.
- Control mode.
- Default scenario.
- Scenario seed.
- State rates.
- Telemetry rate.
- Fault injection mặc định.

Node ID không lấy tự động chỉ từ byte cuối MAC. Toàn bộ MAC có thể dùng làm device UID trong telemetry.

## 11. Kế hoạch triển khai

### Giai đoạn A — Packet compatibility

- Tách định nghĩa gói 17 byte.
- `static_assert(sizeof(...) == 17)`.
- Golden byte test với `<BfffI>`.
- Wireshark xác nhận UDP payload 17 byte.

### Giai đoạn B — Firmware dùng chung hai target

- Khởi tạo NVS, Wi-Fi STA, event group và reconnect backoff.
- Build cùng source cho `esp32` và `esp32s3`.
- Không dùng CSI API trong simulator.

### Giai đoạn C — Generator

- PRNG tái lập.
- Profile/ramp/bounded noise.
- Manual profile.
- Unit test generator không sinh NaN/Inf.

### Giai đoạn D — State và scheduler

- State machine.
- Autonomous/controlled/hybrid.
- Rate limiter.
- Grant/discovery/lease.

### Giai đoạn E — Transport và telemetry

- Feature UDP `8888`.
- Control UDP `8889`.
- Telemetry UDP `8890`.
- Queue bounded, kiểm tra mọi lỗi.

### Giai đoạn F — Fault injection

- Drop/jitter/burst/duplicate/reorder.
- Counter tách riêng lỗi thật và lỗi mô phỏng.

### Giai đoạn G — Kiểm thử phần cứng

- Một ESP32 Classic.
- Một ESP32-S3.
- Nhiều board với ID/zone khác nhau.
- NORMAL/WATCH/EMERGENCY/RECOVERY.
- Pi mất/restart.
- AP mất/reconnect.
- Soak test ít nhất một giờ.

## 12. Tiêu chí hoàn thành giai đoạn phần cứng

- Hai target build thành công.
- Feature datagram luôn đúng 17 byte.
- Pi cũ nhận và unpack được.
- Scenario có thể điều khiển qua UART và UDP.
- Mọi cấu hình quan trọng nằm trong Kconfig/NVS.
- Queue/memory bounded.
- Có telemetry đủ cho dashboard tương lai.
- Có tài liệu wire format và hướng dẫn flash.
- Code quan trọng được comment rõ bằng tiếng Việt, giải thích lý do và failure mode.
- Không có file dịch vụ, Web UI hoặc controller Pi trong thay đổi này.

## 13. Lộ trình giai đoạn Pi sau khi firmware mô phỏng ổn định

Phần này chỉ xác định kiến trúc để firmware hiện tại cung cấp đủ contract; chưa triển khai trong nhiệm vụ phần cứng.

### 13.1. Dịch vụ ingest

- UDP `8888` nhận feature 17 byte và giữ adapter tương thích `<BfffI>`.
- UDP `8890` nhận HELLO/ACK/HEALTH/DISCOVERY_RESPONSE.
- Registry theo node ID/device UID/zone.
- Sequence, data age, measured PPS, packet gap, jitter và stale state.
- Không coi node mất dữ liệu là hành lang an toàn.

### 13.2. Context controller

- State machine toàn hệ thống: `NORMAL`, `WATCH`, `EMERGENCY`, `RECOVERY`.
- Hysteresis và minimum hold-time để tránh đổi trạng thái liên tục.
- Zone targeting.
- ACK tracking, command retry, lease và emergency latch.
- Grant scheduler cho hotspot.
- Discovery scheduler cho node chưa phải hotspot.
- Budget airtime dành riêng cho control, hotspot và background.

### 13.3. Scenario orchestrator

- Chọn profile cho từng node/zone.
- Timeline start/pause/reset.
- Thay rate và grant policy khi đang chạy.
- Fault injection theo node hoặc zone.
- Lưu preset để lặp lại cùng seed.

### 13.4. Local Web dashboard

Các màn hình dự kiến:

- Tổng quan Pi: CPU, RAM, nhiệt độ, queue, socket errors và event-loop lag.
- Network: PPS, throughput, packet age, packet gap, jitter, estimated loss và node online/offline.
- Node table: ID, zone, board type, scenario, state, rate, RSSI, heap và counters.
- Timeline: feature/state/command/ACK/grant/discovery.
- Zone map: normal/watch/hotspot/stale/unknown.
- Control panel: scenario, rate, grant, discovery, lease, fault injection, start/pause/reset.
- Kết quả thử nghiệm: p50/p95/p99 latency, delivery ratio, stale ratio, state-transition time và control ACK latency.

Dashboard dùng WebSocket/SSE cho dữ liệu thời gian thực và REST cho command/config.

### 13.5. Việc phải xử lý trong Pi code hiện tại

Trước khi dùng làm controller đầy đủ:

- Bổ sung import `math` để `math.sqrt()` không bị lỗi.
- Không dùng `except Exception: pass` làm mất lỗi âm thầm.
- Tách receiver, analysis, scheduler, telemetry và Web server.
- Chạy dead-node cleanup theo timer độc lập, không chỉ khi socket timeout.
- Đồng bộ truy cập `nodes/history` giữa các thread.
- Thêm parser telemetry/control mới nhưng không thay công thức `NodeState.update_congestion()` nếu chưa được yêu cầu.

### 13.6. Kiểm thử tích hợp cuối

- 1, 2, 10 và số board tối đa hiện có.
- Mỗi board một node ID duy nhất.
- So sánh autonomous, PI-controlled và hybrid.
- Đo NORMAL, một hotspot, nhiều hotspot, zone spread, recovery.
- Mất Pi, mất AP, Pi restart, node restart và command duplicate.
- Soak test nhiều giờ, xuất CSV/JSON kết quả và replay cùng seed.
