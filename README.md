# WiEvac S3 synthetic FEATURE simulator + Pi 5

Repository implementation hiện tại là hệ thống kiểm thử:

- ESP32-S3 synthetic simulator: `simulator/esp32s3_feature_node/`;
- Raspberry Pi 5 controller/dashboard: `pi_controller/`;
- FEATURE V2 body 150–200 byte, tổng UDP payload 182–232 byte;
- UDP 8888/8889/8890 và Web cục bộ TCP 8000.

Dữ liệu S3 là tổng hợp xác định theo seed, không phải CSI đo được hoặc dữ liệu
đám đông thật. ESP32 Classic không được hỗ trợ. Firmware có sẵn trong `main/`
nằm ngoài phạm vi này và không được sửa/build trong đợt triển khai hiện tại.

Đọc:

- [Hướng dẫn vận hành](HUONG_DAN_VAN_HANH_HE_THONG.md)
- [Logic toàn hệ thống](LogicProject.md)
- [Simulator README](simulator/esp32s3_feature_node/README.md)
- [Pi controller README](pi_controller/README.md)
- [Wire cross-check](pi_controller/PROTOCOL.md)

Kiểm tra nhanh:

```text
python simulator/esp32s3_feature_node/tools/verify_wire_contract.py
cd pi_controller
PYTHONPATH=src pytest -q
```
