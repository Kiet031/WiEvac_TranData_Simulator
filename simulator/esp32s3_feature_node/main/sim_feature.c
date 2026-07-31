/* FEATURE V2 byte contract and synthetic-body provider; no network or heap. */
#include "sim_feature.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "sim_protocol.h"

typedef struct {
    uint32_t seed;
    size_t default_len;
    sim_feature_body_size_pattern_t pattern;
    csi_feature_packet_t sample;
    sim_profile_t profile;
    sim_operational_state_t state;
} sim_body_provider_t;

static sim_body_provider_t provider = {
    .seed = 1u,
    .default_len = 175u,
    .pattern = SIM_FEATURE_BODY_FIXED,
};
static portMUX_TYPE provider_size_lock = portMUX_INITIALIZER_UNLOCKED;

static uint32_t mix32(uint32_t value)
{
    value ^= value >> 16;
    value *= 0x7feb352du;
    value ^= value >> 15;
    value *= 0x846ca68bu;
    return value ^ (value >> 16);
}

static void put_i16(uint8_t *out, int16_t value)
{
    sim_protocol_put_u16(out, (uint16_t)value);
}

void sim_feature_body_provider_configure(uint32_t seed, size_t default_len,
                                         sim_feature_body_size_pattern_t pattern)
{
    provider.seed = seed == 0u ? 1u : seed;
    portENTER_CRITICAL(&provider_size_lock);
    provider.default_len = default_len;
    provider.pattern = pattern;
    portEXIT_CRITICAL(&provider_size_lock);
}

esp_err_t sim_feature_body_provider_set_size(
    size_t default_len, sim_feature_body_size_pattern_t pattern)
{
    if (default_len < WIEVAC_FEATURE_BODY_MIN_SIZE ||
        default_len > WIEVAC_FEATURE_BODY_MAX_SIZE ||
        pattern > SIM_FEATURE_BODY_SCENARIO_DEPENDENT) {
        return ESP_ERR_INVALID_ARG;
    }
    portENTER_CRITICAL(&provider_size_lock);
    provider.default_len = default_len;
    provider.pattern = pattern;
    portEXIT_CRITICAL(&provider_size_lock);
    return ESP_OK;
}

void sim_feature_body_provider_set_sample(const csi_feature_packet_t *packet,
                                          sim_profile_t profile,
                                          sim_operational_state_t state)
{
    if (packet == NULL) return;
    provider.sample = *packet;
    provider.profile = profile;
    provider.state = state;
}

size_t sim_feature_body_requested_size(sim_feature_body_size_pattern_t pattern,
                                       size_t default_len, uint32_t sequence,
                                       sim_operational_state_t state)
{
    if (default_len < WIEVAC_FEATURE_BODY_MIN_SIZE ||
        default_len > WIEVAC_FEATURE_BODY_MAX_SIZE) return 0u;
    if (pattern == SIM_FEATURE_BODY_FIXED) return default_len;
    if (pattern == SIM_FEATURE_BODY_SEEDED_RANDOM) {
        return WIEVAC_FEATURE_BODY_MIN_SIZE +
               (mix32(provider.seed ^ sequence) %
                (WIEVAC_FEATURE_BODY_MAX_SIZE - WIEVAC_FEATURE_BODY_MIN_SIZE + 1u));
    }
    /* Scenario-dependent is still bounded and immediately available. */
    if (state == SIM_STATE_EMERGENCY) return WIEVAC_FEATURE_BODY_MAX_SIZE;
    if (state == SIM_STATE_WATCH) return 175u;
    return WIEVAC_FEATURE_BODY_MIN_SIZE;
}

size_t sim_feature_body_current_requested_size(
    uint32_t sequence, sim_operational_state_t state)
{
    sim_feature_body_size_pattern_t pattern;
    size_t default_len;
    portENTER_CRITICAL(&provider_size_lock);
    pattern = provider.pattern;
    default_len = provider.default_len;
    portEXIT_CRITICAL(&provider_size_lock);
    return sim_feature_body_requested_size(
        pattern, default_len, sequence, state);
}

esp_err_t sim_feature_body_build(uint8_t *out, size_t capacity,
                                 size_t requested_len, uint64_t now_us,
                                 size_t *out_len)
{
    (void)now_us;
    if (out == NULL || out_len == NULL || requested_len < WIEVAC_FEATURE_BODY_MIN_SIZE ||
        requested_len > WIEVAC_FEATURE_BODY_MAX_SIZE || capacity < requested_len ||
        !sim_packet_is_valid(&provider.sample)) return ESP_ERR_INVALID_ARG;

    const uint16_t synthetic_value_count =
        (uint16_t)((requested_len - WIEVAC_SYNTH_BODY_HEADER_SIZE) / 2u);
    const uint8_t trailer_count =
        (uint8_t)(requested_len - WIEVAC_SYNTH_BODY_HEADER_SIZE -
                  ((size_t)synthetic_value_count * 2u));

    /*
     * SYNTHETIC_FEATURE_BODY_V2:
     * magic/version/flags/profile/state/length/count/seed/timestamp,
     * delta/std/SAD/noise-scale/sample-format/trailer-count/reserved.
     */
    sim_protocol_put_u32(&out[0], WIEVAC_SYNTH_BODY_MAGIC);
    out[4] = 2u;
    out[5] = 1u; /* bit 0: synthetic source data */
    out[6] = (uint8_t)provider.profile;
    out[7] = (uint8_t)provider.state;
    sim_protocol_put_u16(&out[8], (uint16_t)requested_len);
    sim_protocol_put_u16(&out[10], synthetic_value_count);
    sim_protocol_put_u32(&out[12], provider.seed);
    sim_protocol_put_u32(&out[16], provider.sample.timestamp);
    /* Summary fields are written after generating values so they are
     * reproducible from the transmitted int16 series, not unrelated targets. */
    memset(&out[20], 0, 16u);
    out[36] = 1u; /* signed int16 little-endian synthetic sample format */
    out[37] = trailer_count;
    out[38] = 0u;
    out[39] = 0u;

    uint32_t prng = mix32(provider.seed ^ provider.sample.timestamp ^
                          ((uint32_t)provider.profile << 24) ^
                          ((uint32_t)provider.state << 16));
    const float target_strength =
        fabsf(provider.sample.delta_amp) + fabsf(provider.sample.std_dev) +
        fabsf(provider.sample.sad_value);
    int32_t amplitude = (int32_t)(target_strength * 768.0f) + 96;
    if (amplitude < 96) amplitude = 96;
    if (amplitude > 1800) amplitude = 1800;
    int64_t sum = 0;
    int64_t sum_squares = 0;
    uint64_t absolute_differences = 0;
    int16_t minimum = INT16_MAX;
    int16_t maximum = INT16_MIN;
    int16_t previous = 0;
    for (uint16_t index = 0; index < synthetic_value_count; ++index) {
        prng = mix32(prng ^ ((uint32_t)index * 0x9e3779b9u));
        const int32_t centered = (int32_t)(prng & 0x7ffu) - 1024;
        const int16_t synthetic_sample =
            (int16_t)((centered * amplitude) / 1024);
        put_i16(&out[WIEVAC_SYNTH_BODY_HEADER_SIZE + ((size_t)index * 2u)],
                synthetic_sample);
        sum += synthetic_sample;
        sum_squares += (int32_t)synthetic_sample * synthetic_sample;
        if (synthetic_sample < minimum) minimum = synthetic_sample;
        if (synthetic_sample > maximum) maximum = synthetic_sample;
        if (index != 0u) {
            absolute_differences +=
                (uint32_t)abs((int32_t)synthetic_sample - previous);
        }
        previous = synthetic_sample;
    }
    const float count = (float)synthetic_value_count;
    const float mean = (float)sum / count;
    float variance = ((float)sum_squares / count) - (mean * mean);
    if (variance < 0.0f) variance = 0.0f;
    const float coherent_delta = (float)(maximum - minimum) / 4096.0f;
    const float coherent_std = sqrtf(variance) / 2048.0f;
    const float coherent_sad =
        synthetic_value_count > 1u
            ? (float)absolute_differences /
                  ((float)(synthetic_value_count - 1u) * 2048.0f)
            : 0.0f;
    sim_protocol_put_f32(&out[20], coherent_delta);
    sim_protocol_put_f32(&out[24], coherent_std);
    sim_protocol_put_f32(&out[28], coherent_sad);
    sim_protocol_put_f32(&out[32], (float)amplitude / 2048.0f);
    if (trailer_count != 0u) {
        out[requested_len - 1u] =
            (uint8_t)mix32(prng ^ (uint32_t)requested_len);
    }
    *out_len = requested_len;
    return ESP_OK;
}

bool sim_feature_frame_is_stale(
    const wievac_feature_frame_t *frame, uint64_t current_us)
{
    return frame == NULL || current_us >= frame->expire_at_us;
}

esp_err_t sim_feature_v2_encode(uint8_t *out, size_t capacity,
                                 uint8_t node_id, uint16_t zone_id,
                                 uint8_t flags, uint32_t sequence,
                                 uint32_t timestamp_ms, uint32_t boot_id,
                                 const uint8_t *body, size_t body_len,
                                 size_t *out_len)
{
    const size_t total_len = WIEVAC_FEATURE_V2_HEADER_SIZE + body_len;
    if (out == NULL || out_len == NULL || body == NULL || node_id == 255u ||
        (flags & ~WIEVAC_FEATURE_ALLOWED_FLAGS) != 0u ||
        body_len < WIEVAC_FEATURE_BODY_MIN_SIZE ||
        body_len > WIEVAC_FEATURE_BODY_MAX_SIZE || capacity < total_len) {
        return ESP_ERR_INVALID_ARG;
    }
    memset(out, 0, total_len);
    /* Fixed offsets: magic0, version4, type5, flags6, header_len7, total8. */
    sim_protocol_put_u32(&out[0], WIEVAC_FEATURE_V2_MAGIC);
    out[4] = WIEVAC_FEATURE_V2_VERSION;
    out[5] = WIEVAC_FEATURE_V2_MESSAGE_DATA;
    out[6] = flags;
    out[7] = WIEVAC_FEATURE_V2_HEADER_SIZE;
    sim_protocol_put_u16(&out[8], (uint16_t)total_len);
    out[10] = node_id;
    out[11] = WIEVAC_FEATURE_ENCODING_STRUCTURED_SYNTH_V2;
    sim_protocol_put_u16(&out[12], zone_id);
    sim_protocol_put_u16(&out[14], 1u);
    sim_protocol_put_u32(&out[16], sequence);
    sim_protocol_put_u32(&out[20], timestamp_ms);
    sim_protocol_put_u32(&out[24], boot_id);
    /* CRC field [28..31] remains zero while calculating the whole frame. */
    memcpy(&out[WIEVAC_FEATURE_V2_HEADER_SIZE], body, body_len);
    sim_protocol_put_u32(&out[28], sim_protocol_crc32(out, total_len));
    *out_len = total_len;
    return ESP_OK;
}

bool sim_feature_v2_validate(const uint8_t *data, size_t length)
{
    if (data == NULL || length < WIEVAC_FEATURE_V2_MIN_TOTAL_SIZE ||
        length > WIEVAC_FEATURE_V2_MAX_TOTAL_SIZE ||
        sim_protocol_get_u32(&data[0]) != WIEVAC_FEATURE_V2_MAGIC ||
        data[4] != WIEVAC_FEATURE_V2_VERSION ||
        data[5] != WIEVAC_FEATURE_V2_MESSAGE_DATA ||
        data[7] != WIEVAC_FEATURE_V2_HEADER_SIZE ||
        (data[6] & ~WIEVAC_FEATURE_ALLOWED_FLAGS) != 0u ||
        data[10] == 255u ||
        data[11] != WIEVAC_FEATURE_ENCODING_STRUCTURED_SYNTH_V2 ||
        sim_protocol_get_u16(&data[14]) != 1u ||
        sim_protocol_get_u16(&data[8]) != length) return false;
    const uint8_t *body = &data[WIEVAC_FEATURE_V2_HEADER_SIZE];
    const size_t body_length = length - WIEVAC_FEATURE_V2_HEADER_SIZE;
    const uint16_t synthetic_value_count = sim_protocol_get_u16(&body[10]);
    const uint8_t trailer_count = body[37];
    if (sim_protocol_get_u32(&body[0]) != WIEVAC_SYNTH_BODY_MAGIC ||
        body[4] != 2u || body[5] != 1u ||
        body[6] >= SIM_PROFILE_COUNT || body[7] > SIM_STATE_RECOVERY ||
        sim_protocol_get_u16(&body[8]) != body_length ||
        body[36] != 1u || trailer_count > 1u || body[38] != 0u ||
        body[39] != 0u ||
        !isfinite(sim_protocol_get_f32(&body[20])) ||
        !isfinite(sim_protocol_get_f32(&body[24])) ||
        !isfinite(sim_protocol_get_f32(&body[28])) ||
        !isfinite(sim_protocol_get_f32(&body[32])) ||
        WIEVAC_SYNTH_BODY_HEADER_SIZE + ((size_t)synthetic_value_count * 2u) +
                trailer_count != body_length) {
        return false;
    }
    int64_t sum = 0;
    int64_t sum_squares = 0;
    uint64_t absolute_differences = 0;
    int16_t minimum = INT16_MAX;
    int16_t maximum = INT16_MIN;
    int16_t previous = 0;
    for (uint16_t index = 0; index < synthetic_value_count; ++index) {
        const int16_t value = (int16_t)sim_protocol_get_u16(
            &body[WIEVAC_SYNTH_BODY_HEADER_SIZE + ((size_t)index * 2u)]);
        sum += value;
        sum_squares += (int32_t)value * value;
        if (value < minimum) minimum = value;
        if (value > maximum) maximum = value;
        if (index != 0u) {
            absolute_differences +=
                (uint32_t)abs((int32_t)value - previous);
        }
        previous = value;
    }
    const float count = (float)synthetic_value_count;
    const float mean = (float)sum / count;
    float variance = ((float)sum_squares / count) - (mean * mean);
    if (variance < 0.0f) variance = 0.0f;
    const float expected_delta = (float)(maximum - minimum) / 4096.0f;
    const float expected_std = sqrtf(variance) / 2048.0f;
    const float expected_sad =
        (float)absolute_differences /
        ((float)(synthetic_value_count - 1u) * 2048.0f);
    if (fabsf(sim_protocol_get_f32(&body[20]) - expected_delta) > 0.0001f ||
        fabsf(sim_protocol_get_f32(&body[24]) - expected_std) > 0.0001f ||
        fabsf(sim_protocol_get_f32(&body[28]) - expected_sad) > 0.0001f) {
        return false;
    }
    uint8_t copy[WIEVAC_FEATURE_V2_MAX_TOTAL_SIZE];
    memcpy(copy, data, length);
    const uint32_t expected = sim_protocol_get_u32(&copy[28]);
    memset(&copy[28], 0, 4u);
    return sim_protocol_crc32(copy, length) == expected;
}
