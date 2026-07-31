# WiEvac ESP32-S3 synthetic FEATURE simulator

Firmware ESP-IDF này chỉ hỗ trợ target `esp32s3`. Nó tạo dữ liệu tổng hợp có
cấu trúc để kiểm thử Raspberry Pi, scheduler, queue, grant, alert, telemetry và
fault injection. Nó không thu CSI hoặc mô phỏng phép đo đám đông thật.

Đặc tính chính:

- body schema `SYN2` 150–200 byte;
- FEATURE V2 header 32 byte, tổng UDP payload 182–232 byte;
- fixed 150/175/200, seeded variable 150–200 và scenario-dependent;
- queue FEATURE latest-wins, TTL/deadline tuyệt đối, P0 ACK/ALERT
  (ERROR_STATUS reserved nhưng chưa có codec);
- GRANT_V2 packet/byte/rate/time, emergency bootstrap 2 gói/300 ms;
- HMAC control mặc định; CRC-only/raw `0xFF` chỉ là option lab;
- runtime body command type 14 cho experiment;
- UDP 8888 FEATURE, 8889 control, 8890 telemetry.

Build tại root repository trong ESP-IDF PowerShell:

```powershell
Remove-Item Env:IDF_TARGET -ErrorAction SilentlyContinue
idf.py -C simulator/esp32s3_feature_node -B build_s3_sim `
  -D SDKCONFIG=sdkconfig.s3.local set-target esp32s3
idf.py -C simulator/esp32s3_feature_node -B build_s3_sim `
  -D SDKCONFIG=sdkconfig.s3.local menuconfig
idf.py -C simulator/esp32s3_feature_node -B build_s3_sim `
  -D SDKCONFIG=sdkconfig.s3.local -p COM6 build flash monitor
```

Host verifier:

```powershell
python simulator/esp32s3_feature_node/tools/verify_wire_contract.py
```

Unity test app:

```powershell
idf.py -C simulator/esp32s3_feature_node/test_apps/unit_test `
  -B build_s3_unit set-target esp32s3 build
idf.py -C simulator/esp32s3_feature_node/test_apps/unit_test `
  -B build_s3_unit -p COM6 flash monitor
```

Hướng dẫn cấu hình, UART, Pi và test end-to-end:
[`../../HUONG_DAN_VAN_HANH_HE_THONG.md`](../../HUONG_DAN_VAN_HANH_HE_THONG.md).
