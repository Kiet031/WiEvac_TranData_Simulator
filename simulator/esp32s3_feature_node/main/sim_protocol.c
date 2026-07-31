/*
 * Mục đích: hiện thực wire codec V1 không phụ thuộc padding/alignment.
 * Trách nhiệm: reject datagram mơ hồ trước khi control tạo side effect.
 * Không được tự cấp key hoặc coi CRC là authentication production.
 */
#include "sim_protocol.h"

#include <string.h>

#include "mbedtls/md.h"

uint16_t sim_protocol_get_u16(const uint8_t *data)
{
    return (uint16_t)data[0] | ((uint16_t)data[1] << 8);
}

uint32_t sim_protocol_get_u32(const uint8_t *data)
{
    return (uint32_t)data[0] | ((uint32_t)data[1] << 8) |
           ((uint32_t)data[2] << 16) | ((uint32_t)data[3] << 24);
}

float sim_protocol_get_f32(const uint8_t *data)
{
    const uint32_t bits = sim_protocol_get_u32(data);
    float value;
    memcpy(&value, &bits, sizeof(value));
    return value;
}

void sim_protocol_put_u16(uint8_t *data, uint16_t value)
{
    data[0] = (uint8_t)value;
    data[1] = (uint8_t)(value >> 8);
}

void sim_protocol_put_u32(uint8_t *data, uint32_t value)
{
    data[0] = (uint8_t)value;
    data[1] = (uint8_t)(value >> 8);
    data[2] = (uint8_t)(value >> 16);
    data[3] = (uint8_t)(value >> 24);
}

void sim_protocol_put_f32(uint8_t *data, float value)
{
    uint32_t bits;
    memcpy(&bits, &value, sizeof(bits));
    sim_protocol_put_u32(data, bits);
}

uint32_t sim_protocol_crc32(const uint8_t *data, size_t length)
{
    uint32_t crc = 0xFFFFFFFFU;
    for (size_t i = 0; i < length; ++i) {
        crc ^= data[i];
        for (unsigned bit = 0; bit < 8U; ++bit) {
            crc = (crc >> 1) ^ (0xEDB88320U & (0U - (crc & 1U)));
        }
    }
    return ~crc;
}

static bool constant_time_equal(const uint8_t *a, const uint8_t *b, size_t length)
{
    uint8_t difference = 0U;
    for (size_t i = 0; i < length; ++i) {
        difference |= a[i] ^ b[i];
    }
    return difference == 0U;
}

static bool crc_valid(const uint8_t *data, size_t signed_length, uint32_t expected)
{
    uint8_t copy[SIM_PROTOCOL_MAX_DATAGRAM];
    if (signed_length > sizeof(copy)) {
        return false;
    }
    memcpy(copy, data, signed_length);
    memset(&copy[30], 0, sizeof(uint32_t));
    return sim_protocol_crc32(copy, signed_length) == expected;
}

static bool hmac_valid(const uint8_t *data, size_t signed_length,
                       const uint8_t *tag, const char *key)
{
    if (key == NULL || key[0] == '\0') {
        return false;
    }
    uint8_t digest[32];
    const mbedtls_md_info_t *info = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
    if (info == NULL ||
        mbedtls_md_hmac(info, (const unsigned char *)key, strlen(key), data,
                        signed_length, digest) != 0) {
        return false;
    }
    return constant_time_equal(digest, tag, SIM_CONTROL_HMAC_SIZE);
}

static bool command_type_supported(uint8_t type)
{
    switch ((sim_command_type_t)type) {
    case SIM_CMD_SET_MODE:
    case SIM_CMD_SET_STATE:
    case SIM_CMD_SET_SCENARIO:
    case SIM_CMD_SET_RATE:
    case SIM_CMD_SET_PROFILE_PARAMS:
    case SIM_CMD_START:
    case SIM_CMD_PAUSE:
    case SIM_CMD_RESET:
    case SIM_CMD_GRANT:
    case SIM_CMD_DISCOVERY_WINDOW:
    case SIM_CMD_SET_FAULTS:
    case SIM_CMD_PING:
    case SIM_CMD_GRANT_V2:
    case SIM_CMD_SET_FEATURE_BODY:
        return true;
    default:
        return false;
    }
}

esp_err_t sim_protocol_decode_control(const uint8_t *data, size_t length,
                                      const char *hmac_key,
                                      bool allow_unsigned_lab,
                                      sim_control_message_t *message)
{
    if (data == NULL || message == NULL || length < SIM_CONTROL_HEADER_SIZE ||
        length > SIM_PROTOCOL_MAX_DATAGRAM) {
        return ESP_ERR_INVALID_ARG;
    }
    if (sim_protocol_get_u32(&data[0]) != SIM_PROTOCOL_MAGIC ||
        data[4] != SIM_PROTOCOL_VERSION ||
        data[7] != SIM_CONTROL_HEADER_SIZE ||
        (data[6] & ~SIM_CONTROL_FLAG_HMAC) != 0U) {
        return ESP_ERR_INVALID_VERSION;
    }
    const uint16_t payload_len = sim_protocol_get_u16(&data[8]);
    const bool has_hmac = (data[6] & SIM_CONTROL_FLAG_HMAC) != 0U;
    const size_t signed_length = SIM_CONTROL_HEADER_SIZE + payload_len;
    const size_t expected_length =
        signed_length + (has_hmac ? SIM_CONTROL_HMAC_SIZE : 0U);
    if (expected_length != length || !command_type_supported(data[5]) ||
        data[10] < SIM_TARGET_NODE ||
        data[10] > SIM_TARGET_ALL_LAB) {
        return ESP_ERR_INVALID_SIZE;
    }
    const uint32_t expected_crc = sim_protocol_get_u32(&data[30]);
    if (!crc_valid(data, signed_length, expected_crc)) {
        return ESP_ERR_INVALID_CRC;
    }
    bool authenticated = false;
    if (has_hmac) {
        authenticated = hmac_valid(data, signed_length, &data[signed_length], hmac_key);
        if (!authenticated) {
            return ESP_ERR_INVALID_MAC;
        }
    } else if (!allow_unsigned_lab) {
        return ESP_ERR_INVALID_MAC;
    }

    message->type = (sim_command_type_t)data[5];
    message->flags = data[6];
    message->payload_len = payload_len;
    message->target_kind = (sim_target_kind_t)data[10];
    message->target_id = data[11];
    message->target_zone = sim_protocol_get_u16(&data[12]);
    message->controller_boot_id = sim_protocol_get_u32(&data[14]);
    message->command_sequence = sim_protocol_get_u32(&data[18]);
    message->ttl_or_lease_ms = sim_protocol_get_u32(&data[22]);
    message->issued_at_ms = sim_protocol_get_u32(&data[26]);
    message->payload = &data[SIM_CONTROL_HEADER_SIZE];
    message->authenticated = authenticated || allow_unsigned_lab;
    if (message->ttl_or_lease_ms == 0U ||
        message->ttl_or_lease_ms > 3600000U) {
        return ESP_ERR_INVALID_ARG;
    }
    return ESP_OK;
}

esp_err_t sim_protocol_encode_telemetry(sim_telemetry_type_t type, uint32_t sequence,
                                        const uint8_t *payload, uint16_t payload_len,
                                        uint8_t *output, size_t capacity,
                                        size_t *output_length)
{
    const size_t total = SIM_TELEMETRY_HEADER_SIZE + payload_len;
    uint16_t exact_payload_len = 0U;
    switch (type) {
    case SIM_TELEM_HELLO: exact_payload_len = 40U; break;
    case SIM_TELEM_ACK: exact_payload_len = 16U; break;
    case SIM_TELEM_HEALTH_EXTENDED: exact_payload_len = 144U; break;
    case SIM_TELEM_DISCOVERY_RESPONSE: exact_payload_len = 16U; break;
    case SIM_TELEM_HEALTH_COMPACT: exact_payload_len = 64U; break;
    case SIM_TELEM_ALERT_SUMMARY: exact_payload_len = 32U; break;
    case SIM_TELEM_ERROR_STATUS:
    default: return ESP_ERR_NOT_SUPPORTED;
    }
    if (output == NULL || output_length == NULL || total > capacity ||
        total > SIM_PROTOCOL_MAX_DATAGRAM ||
        (payload_len > 0U && payload == NULL) ||
        payload_len != exact_payload_len) {
        return ESP_ERR_INVALID_ARG;
    }
    memset(output, 0, SIM_TELEMETRY_HEADER_SIZE);
    sim_protocol_put_u32(&output[0], SIM_PROTOCOL_MAGIC);
    output[4] = SIM_PROTOCOL_VERSION;
    output[5] = (uint8_t)type;
    sim_protocol_put_u16(&output[6], payload_len);
    sim_protocol_put_u32(&output[8], sequence);
    if (payload_len > 0U) {
        memcpy(&output[SIM_TELEMETRY_HEADER_SIZE], payload, payload_len);
    }
    sim_protocol_put_u32(&output[12], sim_protocol_crc32(output, total));
    *output_length = total;
    return ESP_OK;
}
