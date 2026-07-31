/*
 * Mục đích: encode/decode tường minh control/telemetry V1.
 * Trách nhiệm: endian, bounds, CRC32 và HMAC authentication tùy cấu hình.
 * Không được cast raw buffer thành C struct hoặc tạo side effect.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#define SIM_PROTOCOL_MAGIC 0x43535657U /* bytes "WVSC" */
#define SIM_PROTOCOL_VERSION 1U
#define SIM_CONTROL_HEADER_SIZE 34U
#define SIM_CONTROL_HMAC_SIZE 16U
#define SIM_TELEMETRY_HEADER_SIZE 16U
#define SIM_PROTOCOL_MAX_DATAGRAM 256U
#define SIM_CONTROL_FLAG_HMAC 0x01U

/** @brief Target command V1; parser kiểm tra trước side effect. */
typedef enum {
    SIM_TARGET_NODE = 1,
    SIM_TARGET_ZONE = 2,
    SIM_TARGET_ALL_LAB = 3
} sim_target_kind_t;

/** @brief Command V1 ổn định trên wire. */
typedef enum {
    SIM_CMD_SET_MODE = 1,
    SIM_CMD_SET_STATE = 2,
    SIM_CMD_SET_SCENARIO = 3,
    SIM_CMD_SET_RATE = 4,
    SIM_CMD_SET_PROFILE_PARAMS = 5,
    SIM_CMD_START = 6,
    SIM_CMD_PAUSE = 7,
    SIM_CMD_RESET = 8,
    SIM_CMD_GRANT = 9,
    SIM_CMD_DISCOVERY_WINDOW = 10,
    SIM_CMD_SET_FAULTS = 11,
    SIM_CMD_PING = 12,
    SIM_CMD_GRANT_V2 = 13,
    SIM_CMD_SET_FEATURE_BODY = 14
} sim_command_type_t;

/** @brief Telemetry message types trên UDP 8890. */
typedef enum {
    SIM_TELEM_HELLO = 1,
    SIM_TELEM_ACK = 2,
    SIM_TELEM_HEALTH_EXTENDED = 3,
    SIM_TELEM_DISCOVERY_RESPONSE = 4,
    SIM_TELEM_ERROR_STATUS = 5,
    SIM_TELEM_HEALTH_COMPACT = 6,
    SIM_TELEM_ALERT_SUMMARY = 7
} sim_telemetry_type_t;

/* Tên cũ giữ ở source-level để code tích hợp cũ vẫn compile đúng type 3. */
#define SIM_TELEM_HEALTH SIM_TELEM_HEALTH_EXTENDED

/**
 * @brief Control envelope đã decode.
 *
 * Header wire 34 byte little-endian:
 * magic[0..3], version[4], type[5], flags[6], header_len[7],
 * payload_len[8..9], target_kind[10], target_id[11], target_zone[12..13],
 * controller_boot_id[14..17], command_sequence[18..21],
 * ttl_or_lease_ms[22..25], issued_at_ms[26..29], crc32[30..33].
 * Nếu flags.HMAC, 16 byte tag nằm sau payload. Parser sở hữu pointer payload
 * chỉ trong thời gian buffer recv còn hiệu lực; hàm decode không block.
 */
typedef struct {
    sim_command_type_t type;
    uint8_t flags;
    sim_target_kind_t target_kind;
    uint8_t target_id;
    uint16_t target_zone;
    uint32_t controller_boot_id;
    uint32_t command_sequence;
    uint32_t ttl_or_lease_ms;
    uint32_t issued_at_ms;
    const uint8_t *payload;
    uint16_t payload_len;
    bool authenticated;
} sim_control_message_t;

/** @brief CRC32 IEEE cho protocol; hàm thuần, không block. */
uint32_t sim_protocol_crc32(const uint8_t *data, size_t length);

/** @brief Helper đọc little-endian không alignment; hàm thuần, không block. */
uint16_t sim_protocol_get_u16(const uint8_t *data);
uint32_t sim_protocol_get_u32(const uint8_t *data);
float sim_protocol_get_f32(const uint8_t *data);

/** @brief Helper ghi little-endian không alignment; hàm thuần, không block. */
void sim_protocol_put_u16(uint8_t *data, uint16_t value);
void sim_protocol_put_u32(uint8_t *data, uint32_t value);
void sim_protocol_put_f32(uint8_t *data, float value);

/**
 * @brief Decode/validate length, magic, version, CRC và HMAC.
 *
 * hmac_key rỗng không thể xác thực signed packet. unsigned chỉ được nhận khi
 * allow_unsigned_lab=true. Không tạo side effect và không block.
 */
esp_err_t sim_protocol_decode_control(const uint8_t *data, size_t length,
                                      const char *hmac_key,
                                      bool allow_unsigned_lab,
                                      sim_control_message_t *message);

/**
 * @brief Encode telemetry bounded.
 *
 * Header wire 16 byte little-endian: magic[0..3], version[4], type[5],
 * payload_len[6..7], sequence[8..11], crc32[12..15], rồi payload.
 * CRC được tính với trường CRC bằng 0. Không malloc và không block.
 */
esp_err_t sim_protocol_encode_telemetry(sim_telemetry_type_t type, uint32_t sequence,
                                        const uint8_t *payload, uint16_t payload_len,
                                        uint8_t *output, size_t capacity,
                                        size_t *output_length);
