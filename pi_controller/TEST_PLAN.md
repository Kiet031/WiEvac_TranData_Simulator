# WiEvac S3/Pi test plan

## Test tự động

```bash
cd pi_controller
PYTHONPATH=src pytest -q
python ../simulator/esp32s3_feature_node/tools/verify_wire_contract.py
```

Các test kiểm tra codec/golden vectors, kích thước 182/207/232, CRC/HMAC,
orphan merge, duplicate logical ID, sequence/boot binding, alert lifecycle,
ACK binding, pressure hysteresis, Critical minimum grant và retention SQLite.

## Test lab bắt buộc

1. Flash một hoặc nhiều ESP32-S3 simulator có UID thật và logical ID riêng.
2. Xác nhận HELLO trước khi FEATURE được gắn vào registry.
3. Chạy body 150/175/200, kiểm tra dashboard báo tổng 182/207/232.
4. Với `controlled` và `hybrid`, xác nhận không gửi duy trì khi thiếu grant.
5. Vào EMERGENCY khi chưa có grant: không quá 2 bootstrap packet/300 ms; sau
   đó phải chờ grant, ALERT/HEALTH vẫn hoạt động.
6. Gửi lại command giống hệt: ACK idempotent, không lặp side effect. Gửi sai
   HMAC, sai boot ID, sequence cũ và source sai: phải bị từ chối.
7. Ngắt Wi-Fi/Pi, khởi động lại Pi, khởi động lại node và kiểm tra stale,
   offline, boot reset, reconnect/backoff.
8. Chạy 1/5/10 Hz, fault loss/jitter và tải 1000 pps có đo CPU/RSS/queue/lag.
9. Soak tối thiểu một giờ trên Pi 5 + S3; ghi reboot/watchdog, packet loss,
   ACK latency, SQLite growth và nhiệt độ.

Build Unity app mới chỉ chứng minh test on-target biên dịch. Các bước cần radio,
GPIO, board, Pi 5 hoặc thực thi Unity qua serial phải được ghi là hardware-only
nếu chưa chạy.
