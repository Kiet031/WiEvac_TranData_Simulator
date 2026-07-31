# WiEvac ESP32-S3 synthetic simulator wire contract

Nguồn triển khai chuẩn là `sim_feature.*`, `sim_protocol.*`, `sim_health.*`,
`sim_control.*` và `wievac_pi/protocol/codec.py`. Mọi integer và float32 dùng
little-endian. Dữ liệu SYN2 là dữ liệu tổng hợp xác định, không phải CSI.

## FEATURE V2 — UDP 8888

Magic số `0x32564657`, byte truyền `57 46 56 32` (`WFV2`). Header đúng 32 byte:

| Offset | Size | Kiểu | Trường |
| ---: | ---: | --- | --- |
| 0 | 4 | u32 | magic |
| 4 | 1 | u8 | version `2` |
| 5 | 1 | u8 | type `1` FEATURE_DATA |
| 6 | 1 | bits | flags |
| 7 | 1 | u8 | header_len `32` |
| 8 | 2 | u16 | total_len `182..232` |
| 10 | 1 | u8 | logical_node_id, `255` cấm |
| 11 | 1 | u8 | encoding: `1` legacy read-only, `2` SYN2 active |
| 12 | 2 | u16 | zone_id |
| 14 | 2 | u16 | `sample_count`; hiện bắt buộc bằng `1` |
| 16 | 4 | u32 | sequence modulo 2^32 |
| 20 | 4 | u32 | node monotonic timestamp_ms |
| 24 | 4 | u32 | node boot_id |
| 28 | 4 | u32 | CRC32 |
| 32 | 150..200 | bytes | synthetic original FEATURE body |

Flags được hỗ trợ: bit 0 emergency, bit 3 simulator body, bit 4
grant-controlled, bit 5 emergency bootstrap. Bit 1 compressed, bit 2 batched
và bit 6..7 chưa hỗ trợ, phải bằng 0. Vì contract hiện unbatched,
`sample_count=0`, `sample_count>1` hoặc cờ batched đều bị từ chối.

CRC phủ toàn bộ datagram, trong lúc tính đặt byte 28..31 bằng 0.

## SYN2 body

Magic `0x324e5953`, byte truyền `53 59 4e 32` (`SYN2`). Metadata đúng 40 byte:

| Offset | Size | Kiểu | Trường |
| ---: | ---: | --- | --- |
| 0 | 4 | u32 | SYN2 magic |
| 4 | 1 | u8 | schema_version `2` |
| 5 | 1 | bits | bit 0 synthetic source; bit khác 0 |
| 6 | 1 | u8 | profile `0..8` |
| 7 | 1 | u8 | operational state `0..5` |
| 8 | 2 | u16 | declared body length `150..200` |
| 10 | 2 | u16 | `synthetic_value_count` |
| 12 | 4 | u32 | deterministic seed |
| 16 | 4 | u32 | node monotonic timestamp_ms, bằng header |
| 20 | 4 | f32 | delta_amp tái tính từ series |
| 24 | 4 | f32 | std_dev tái tính từ series |
| 28 | 4 | f32 | sad_value tái tính từ series |
| 32 | 4 | f32 | noise_scale |
| 36 | 1 | u8 | sample format `1`: signed int16 LE |
| 37 | 1 | u8 | odd-byte trailer count `0` hoặc `1` |
| 38 | 2 | u16 | reserved `0` |
| 40 | N×2 | i16[] | deterministic synthetic values |
| cuối | 0/1 | u8 | deterministic odd-byte trailer |

Ràng buộc: `40 + synthetic_value_count*2 + trailer_count == body_len`.
Firmware sinh series theo seed/profile/state, sau đó ghi:

- `delta_amp = (max-min)/4096`;
- `std_dev = population_stddev/2048`;
- `sad_value = mean(abs(x[i]-x[i-1]))/2048`.

Validator C và Python kiểm tra lại với tolerance `1e-4`. Mọi byte đều được khởi
tạo. Fixture đầy đủ đầu vào/hex/CRC/SHA-256 nằm tại
`simulator/esp32s3_feature_node/tools/protocol_golden_fixtures.json`:
150/182/`0x0d5c7e56`, 175/207/`0x915c2d1d`,
200/232/`0x09e93594`.

## Telemetry — UDP 8890

Header chung 16 byte: magic `WVSC` u32 ở 0, version `1` u8 ở 4, type u8 ở 5,
payload_len u16 ở 6, sequence u32 ở 8, CRC32 u32 ở 12. CRC phủ header+payload
với byte 12..15 bằng 0.

Payload được hỗ trợ và kích thước datagram:

| Type | Payload/datagram | Layout |
| ---: | ---: | --- |
| 1 HELLO | 40/56 | UID[6]@0; node u8@6; device u8@7; zone u16@8; boot u32@10; protocol major/minor u8@14/15; label UTF-8 NUL-padded[24]@16 |
| 2 ACK | 16/32 | controller_boot u32@0; command_sequence u32@4; ESP-IDF status u16@8; duplicate bool@10; reserved[5]@11=0 |
| 3 HEALTH_EXTENDED | 144/160 | identity/state@0..31; generated/sent/socket/queue/stale/injected-drop u64@32/40/48/56/64/72; injected dup/reorder u32@80/84; queue depth/high-water u16@88/90; lease sequence/remaining u32@92/96; free/min heap u32@100/104; reconnect u32@108; delta/std/SAD f32@112/116/120; feature timestamp u32@124; invalid command u32@128; lease age u32@132; firmware ASCII[8]@136 |
| 4 DISCOVERY_RESPONSE | 16/32 | epoch u32@0; hash slot u16@4; node u8@6; zone u16@7; UID[6]@9; flags@15 (chỉ bit 0) |
| 6 HEALTH_COMPACT | 64/80 | UID/node/device/zone@0..9; profile/state/link/mode u8@10..13; flags u16@14; uptime u32@16; desired/generated/sent rate x100 u16@20/22/24; RSSI i8 dBm@26; queue depth u8@27; generated/send/socket/queue/stale/deadline u32@28/32/36/40/44/48; delta/std/SAD f32@52/56/60 |
| 7 ALERT_SUMMARY | 32/48 | UID[6]@0; node@6; level@7; zone u16@8; flags u16@10; boot u32@12; alert sequence u32@16; node timestamp u32@20; pending body len u16@24; desired rate x100 u16@26; reason bits u32@28 |

Type 5 ERROR_STATUS được giữ làm ID dự phòng nhưng không có encoder/decoder
payload chính xác trong firmware hiện tại, vì vậy không được coi là hỗ trợ và
bị codec từ chối.

## Control — UDP 8889

Header đúng 34 byte:

| Offset | Size | Kiểu | Trường |
| ---: | ---: | --- | --- |
| 0 | 4 | u32 | magic `WVSC` |
| 4 | 1 | u8 | version `1` |
| 5 | 1 | u8 | command type `1..14` |
| 6 | 1 | bits | bit 0 HMAC; bit khác 0 |
| 7 | 1 | u8 | header_len `34` |
| 8 | 2 | u16 | payload_len |
| 10 | 1 | enum | target 1 node, 2 zone, 3 all-lab |
| 11 | 1 | u8 | target node |
| 12 | 2 | u16 | target zone |
| 14 | 4 | u32 | controller boot ID |
| 18 | 4 | u32 | command sequence |
| 22 | 4 | u32 | lease/TTL ms, `1..3600000` |
| 26 | 4 | u32 | controller monotonic issued_at_ms |
| 30 | 4 | u32 | CRC32 |
| 34 | P | bytes | command payload |
| 34+P | 0/16 | bytes | truncated HMAC-SHA256 tag |

CRC phủ header+payload, CRC field bằng 0 khi tính; không phủ HMAC tag. Nếu bit
HMAC bật, HMAC-SHA256 phủ chính header+payload đã chứa CRC và lấy 16 byte đầu.
Node xác thực trước side effect, khóa theo controller boot/sequence, ACK lại
duplicate hợp lệ và từ chối replay/stale lease.

Payload:

| Type | Bytes | Layout |
| ---: | ---: | --- |
| 1 SET_MODE | 1 | mode u8: 0 autonomous, 1 Pi-controlled, 2 hybrid |
| 2 SET_STATE | 1 | state u8 `0..5` |
| 3 SET_SCENARIO | 1 | synthetic profile u8 `0..8` |
| 4 SET_RATE | 2 | rate_hz u16 LE |
| 5 SET_PROFILE_PARAMS | 60 | profile@0; reserved[3]=0; 7 f32@4; warmup/start/ramp-up/hold/ramp-down/duration u32@32..55; seed u32@56 |
| 6 START | 0 | — |
| 7 PAUSE | 0 | — |
| 8 RESET | 0 | — |
| 9 GRANT legacy | 12 | grant_id/max_packets/duration_ms, mỗi trường u32 |
| 10 DISCOVERY_WINDOW | 13 | epoch u32; zone/slots/slot_ms/guard_ms u16; reserved flags u8=0 |
| 11 SET_FAULTS | 14 | loss/duplicate/reorder/burst u8; jitter min/max u16 ms; pause u32 ms; force_disconnect bool; expire_lease bool |
| 12 PING | 0 | — |
| 13 GRANT_V2 | 20 | grant_id/max_packets/max_bytes/duration_ms u32; max_rate_x100 u16; flags u16 |
| 14 SET_FEATURE_BODY | 3 | policy u8; body/default length u16 |

GRANT_V2 chỉ cho phép flags bit 0 `REPLACE`; bit khác phải 0. Quota byte tính
trên toàn bộ datagram 182..232 byte và chỉ trừ khi `sendto()` nhận đủ byte.

SET_FEATURE_BODY policy: 0 fixed (length đúng 150, 175 hoặc 200); 1 seeded
variable (default 150..200, mỗi frame vẫn bounded); 2 scenario-dependent
(EMERGENCY=200, WATCH=175, trạng thái khác=150; trường length vẫn phải
150..200). Payload không có reserved byte.

ACK status là giá trị `esp_err_t` bị thu gọn u16: 0 thành công; non-zero là lỗi
size/argument/state/not-supported/auth/CRC tương ứng. Pi không được coi command
thành công trước ACK status 0.

## CRC32

CRC là CRC-32/ISO-HDLC (IEEE): polynomial normal `0x04C11DB7`, reflected
polynomial triển khai `0xEDB88320`, refin/refout true, initial
`0xFFFFFFFF`, final XOR `0xFFFFFFFF`, không augmentation. Kết quả tương thích
`zlib.crc32`. Reserved, length, enum, finite float, CRC và HMAC đều được kiểm
tra trước orchestration/side effect.
