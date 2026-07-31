# AGENTS.md — QUY TẮC CODEX CHO DỰ ÁN WIEVAC

Phạm vi áp dụng: toàn bộ repository WiEvac.

Tệp này là nguồn quy tắc dự án dành cho Codex. Các thư mục hoặc tệp luật cũ của công cụ khác như `.agent/`, `.agents/`, `.claude/`, `.gitnexus/`, `CLAUDE.md` và `AGENT.md` không thuộc quy trình Codex của dự án; không đọc hoặc áp dụng chúng.

## 1. Mục tiêu và phạm vi

- Firmware ESP32-S3 thu CSI, giữ xử lý DSP tại biên và gửi feature nhỏ qua UDP tới Raspberry Pi 5.
- Pi 5 thực hiện phân tích xu hướng, đánh giá đám đông và điều phối trạng thái mạng.
- Khi nhiệm vụ chỉ yêu cầu firmware node, không sửa `pi_v5_ai_core.py`.
- Không mở rộng sang thuật toán AI, D* Lite, giao diện hoặc phần cứng khác nếu người dùng chưa yêu cầu.

## 2. Vùng bất biến bắt buộc

Không thay đổi công thức hoặc hành vi của pipeline CSI/DSP hiện có trong `main/app_main.c`, bao gồm:

- `MEDIAN_WINDOW`, macro `SWAP` và hàm `get_median()`.
- Cách đọc I/Q, bù gain và chọn/bỏ subcarrier.
- Median filter, fast EMA, slow EMA và công thức `dynamic_alpha`.
- Welford mean/variance, cách tính SAD và cửa sổ 100 callback.
- Công thức tạo `delta_amp`, `std_dev`, `sad_value`.
- Logic reset accumulator, `g_force_calibrate` và AGC hiện có.
- Logic fail-safe standalone dựa trên feature hiện có, trừ khi người dùng yêu cầu thay đổi riêng.

Giữ nguyên gói feature legacy:

```c
typedef struct __attribute__((packed)) {
    uint8_t  node_id;
    float    delta_amp;
    float    std_dev;
    float    sad_value;
    uint32_t timestamp;
} csi_feature_packet_t;
```

Gói này phải luôn có kích thước 17 byte và tương thích với:

```python
struct.unpack("<BfffI", data)
```

Chỉ được thay adapter ở cuối callback để enqueue non-blocking hoặc thêm wrapper đo callback. Không đưa socket, HMAC, NVS, delay, log theo gói, cấp phát động hoặc state machine vào CSI callback.

## 3. Nguyên tắc truyền tải

- Dùng UDP nhưng không coi UDP broadcast là truyền tin đảm bảo.
- Lệnh thay đổi trạng thái phải có version, controller boot ID, sequence, xác thực, ACK, idempotence và lease.
- Dữ liệu phải có sequence, node boot ID, timestamp monotonic, TTL và độ dài được kiểm tra.
- Không gửi lặp feature cũ để giả tăng tần số dữ liệu.
- Tần số feature mới thực tế bằng tần số callback CSI chia cho 100 khi DSP vẫn dùng cửa sổ 100 callback.
- Mọi queue phải hữu hạn và dùng ưu tiên P0/P1/P2.
- P0 được phục vụ trước; P1 ưu tiên feature mới nhất; P2 được drop trước khi ảnh hưởng P0.
- Packet hết TTL phải bị loại bỏ trước khi gửi.
- Kiểm tra kết quả của mọi thao tác queue, socket, bind, send, receive và API ESP-IDF quan trọng.
- Không bỏ qua lỗi âm thầm và không tạo vòng retry/reconnect nóng.

## 4. Trạng thái và fail-safe

Hỗ trợ tách biệt:

- Trạng thái hoạt động: `BOOT`, `CALIBRATING`, `NORMAL`, `WATCH`, `EMERGENCY`, `RECOVERY`.
- Trạng thái kết nối: `HEALTHY`, `DEGRADED`, `DISCONNECTED`.

Các quy tắc an toàn:

- ESP32-S3 phải tiếp tục thu CSI khi bị hạn chế gửi dữ liệu.
- Trong EMERGENCY, node không được im lặng hoàn toàn: P0 và discovery/health vẫn hoạt động.
- Emergency phải latch; mất Pi hoặc hết lease không được tự chuyển về NORMAL.
- Lệnh calibrate phải được xác thực. Mặc định không nhận raw `0xFF` trong giao thức sản phẩm.
- Không tự tạo bộ phân loại SOS đám đông mới trên ESP32 nếu chưa được yêu cầu; Pi tiếp tục phân loại từ feature DSP hiện có.
- Discovery dùng slot hash thay đổi theo epoch và retry ở epoch sau; không dùng `node_id × 2 ms` và không tuyên bố loại bỏ collision tuyệt đối.

## 5. Định danh, cấu hình và bảo mật

- Không dùng riêng byte cuối MAC làm danh tính chuẩn.
- Dùng toàn bộ MAC làm device UID; logical node ID và zone ID được provision bằng Kconfig/NVS.
- Không hard-code credential hoặc key production.
- Cho phép cấu hình lab rõ ràng, nhưng phải tách khỏi build production.
- Với Protocol V1, serialize từng trường theo wire format xác định; không truyền raw C struct có padding.
- Xác thực command và chống replay trước khi tạo side effect.
- Không log password, PMK, PSK, HMAC key hoặc dữ liệu bí mật.

## 6. FreeRTOS, bộ nhớ và hiệu năng

- Không block, không malloc và không gọi network trong CSI/Wi-Fi callback.
- Không cấp phát heap theo từng packet sau khởi tạo nếu có thể tránh.
- Queue, buffer, packet pool và lịch retry đều phải bounded.
- Một task duy nhất sở hữu đường TX hoặc phải có cơ chế đồng bộ rõ ràng.
- Không log từng feature trong đường chạy bình thường.
- Dùng monotonic time cho TTL, lease, backoff và rate limiter.
- Giữ `WIFI_PS_NONE` mặc định cho đến khi phép đo A/B chứng minh power-save không phá nhịp CSI/control.

## 7. Quy tắc sửa repository

Trước khi sửa:

- Đọc `README.md`, source liên quan, CMake, manifest, `sdkconfig.defaults` và cấu hình cần thiết.
- Chạy `git status`; không ghi đè thay đổi chưa commit của người dùng.
- Xác định rõ file và symbol sẽ bị ảnh hưởng.

Khi sửa:

- Ưu tiên module nhỏ: protocol, security, state và transport.
- Không refactor DSP chỉ để làm code đẹp hơn.
- Không sửa file generated trong `build/` hoặc component bên thứ ba nếu không bắt buộc.
- Không đổi dependency lớn nếu giải pháp có thể dùng ESP-IDF hiện có.
- Không commit hoặc push nếu người dùng chưa yêu cầu.

Sau khi sửa:

- Chạy `git diff --check` và xem toàn bộ diff.
- Build thật cho target `esp32s3`.
- Chạy test protocol, serialize, security, queue và state có thể chạy được.
- Báo rõ test nào không chạy được và nguyên nhân.

## 8. Tiêu chí bàn giao

Kết quả cuối phải nêu:

- File đã tạo hoặc sửa.
- Phần DSP được chứng minh không đổi.
- Wire format và giới hạn kích thước packet.
- Kết quả build/test.
- Cách cấu hình, flash và test trên board.
- Yêu cầu tích hợp còn lại phía Pi.
- Giả định, rủi ro và giới hạn chưa được kiểm chứng thực tế.

Không dùng các khẳng định tuyệt đối như “100% không mất gói”, “không collision”, “mạng bất tử” hoặc “scale vô hạn”.

Các quy tắc ngoài phạm vi nhiệm vụ cụ thể có thể bỏ qua. Các mục dùng từ “không được”, “phải”, “giữ nguyên” hoặc “bắt buộc” không được bỏ qua nếu chưa có chỉ dẫn mới trực tiếp từ người dùng.
